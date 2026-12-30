#include "song_downloads.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <iterator>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "src/Content/live_content.h"
#include "src/Content/package_scan.h"
#include "src/config.h"
#include "src/paths.h"
#include "src/settings.h"
#include "download_records.h"
#include "file_hosts.h"
#include "song_unpack.h"
#include "web_client.h"

namespace band3::rhythmverse {

namespace fs = std::filesystem;

namespace {

// songs found by searches, kept for downloading; past this many they're
// forgotten, and the page's next search finds them again
constexpr size_t kMaxRemembered = 5000;
// bigger than any song's package
constexpr int64_t kMaxBytes = int64_t{4} << 30;
// how long LocalFiles' listing is kept: songs copied into the folders show up
// as downloaded this long after
constexpr std::chrono::seconds kListingAge{60};
// The update check at launch waits for the game's own loading first, and asks
// nothing when the last check was this recent (a launch after a launch);
// asked for on the page, it goes straight away
constexpr std::chrono::seconds kCheckDelay{30};
constexpr int64_t kCheckInterval = 12 * 60 * 60;
// between the pages it reads, as RhythmVerse's API isn't band3's to load
constexpr std::chrono::seconds kCheckPause{2};
// past this many, the check stops where it is: years of RhythmVerse's updates,
// which only a download folder older than band3's downloading would need
constexpr int32_t kMaxCheckPages = 50;

// leaked, so a download still running when band3 closes never touches a
// destroyed object
struct State {
    std::mutex mutex;
    std::unordered_map<std::string, Song> known;
    std::deque<std::string> known_order;  // oldest first, for forgetting
    std::vector<Download> downloads;
    std::deque<std::string> queue;
    bool working = false;  // the download thread is running
    std::atomic<bool> stopping{false};
    // LocalFiles' listing, and when it was made; listings happen one at a time
    std::mutex files_mutex;
    std::set<std::pair<std::string, int64_t>> files;
    std::set<fs::path> paths;  // the same files' paths
    std::chrono::steady_clock::time_point files_time;
    bool files_stale = true;
    // rhythmverse.json's; it has a lock of its own, never taken with mutex held
    RecordsStore records{[](const std::string& what) { REXLOG_WARN("RhythmVerse: {}", what); }};
    // the update check: its thread running, asking RhythmVerse, asked for on
    // the page, and why the last one failed
    bool check_thread = false;
    bool checking = false;
    bool check_asked = false;
    std::string check_error;
};

State& TheState() {
    static State* state = new State;
    return *state;
}

// the state's mutex held
Download* FindDownload(State& state, std::string_view file_id) {
    for (auto& d : state.downloads) {
        if (d.file_id == file_id) return &d;
    }
    return nullptr;
}

std::string CheckPackage(std::string_view first) {
    // its packages are looked at once it's here (song_unpack.h)
    if (LooksLikeZip(first)) return {};
    if (first.starts_with("Rar!") || first.starts_with("7z\xbc\xaf")) {
        return "it's a .rar or .7z, which band3 can't open, so it wasn't kept";
    }
    const auto header = content::ParsePackageHeader(
        std::span(reinterpret_cast<const uint8_t*>(first.data()), first.size()));
    if (!header) return "it isn't an Xbox 360 package (CON or LIVE), so it wasn't kept";
    if (std::ranges::find(content::kRb3TitleIds, header->title_id) == std::end(content::kRb3TitleIds)) {
        return "it isn't a Rock Band package, so it wasn't kept";
    }
    return {};
}

int64_t NowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// downloads left half done by a band3 that didn't close normally
void RemovePartials(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        // rhythmverse.json's isn't a download: another thread may be writing it
        if (entry.path().stem() == fs::path(kRecordsFile)) continue;
        if (entry.path().extension() == fs::path(content::kPartialSuffix)) {
            fs::remove(entry.path(), ec);
        }
    }
}

// "" and the files it's in (name, in folder, and beside it the rest of a
// zip's), or why not
std::string DownloadOne(const Song& song, const fs::path& folder, const fs::path& name,
                        std::vector<fs::path>& files) {
    std::string url;
    if (std::string error = file_hosts::Resolve(song.download_url, url); !error.empty()) return error;
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) return "couldn't make the folder " + rex::string::PathToUTF8(folder) + ": " + ec.message();
    const fs::path path = folder / name;
    fs::path partial = path;
    partial += content::kPartialSuffix;

    auto& state = TheState();
    web::DownloadHooks hooks;
    hooks.peek = content::kHeaderBytes;
    bool zipped = false;
    hooks.check = [&](std::string_view first) {
        zipped = LooksLikeZip(first);
        return CheckPackage(first);
    };
    hooks.progress = [&](int64_t received, int64_t total) {
        std::lock_guard lock(state.mutex);
        if (Download* d = FindDownload(state, song.file_id)) {
            d->received = received;
            d->total = total;
        }
        return !state.stopping.load();
    };
    std::string error = web::Download(url, partial, hooks, kMaxBytes);
    if (!error.empty()) return error;
    if (zipped) {
        Unpacked unpacked = UnpackSongs(partial, path, [&] { return state.stopping.load(); });
        fs::remove(partial, ec);
        files = std::move(unpacked.files);
        return unpacked.error;
    }
    fs::rename(partial, path, ec);
    if (ec) {
        fs::remove(partial, ec);
        return "couldn't put the file in place: " + ec.message();
    }
    files = {path};
    return {};
}

// how long a finished download may wait for those queued after it, before
// the game is told of it anyway
constexpr std::chrono::seconds kMaxAnnounceWait{30};

void Work() {
    auto& state = TheState();
    const fs::path folder = DownloadFolder();
    RemovePartials(folder);
    // finished downloads the game hasn't been told of: it's told of them
    // together once the queue is empty, so songs queued close together cost
    // the game one refresh of its listings (in the Music Library it refreshes
    // at each announcement), or after kMaxAnnounceWait, so a long queue
    // doesn't hold back the first songs
    std::vector<fs::path> finished;
    std::chrono::steady_clock::time_point first_finished;
    const auto announce = [&] {
        if (finished.empty()) return;
        content::AddLivePackages(finished);
        finished.clear();
    };
    while (true) {
        // first, outside the lock: it may read the download folder
        const DownloadRecords records = state.records.Current(folder);
        Song song;
        bool update = false;
        // an update goes beside the file it's for, which the game may have
        // open, and takes its place at the next launch (content/package_scan.h)
        fs::path name;
        {
            std::lock_guard lock(state.mutex);
            if (state.queue.empty() || state.stopping) {
                state.working = false;
                break;
            }
            const std::string file_id = state.queue.front();
            state.queue.pop_front();
            song = state.known.at(file_id);
            if (Download* d = FindDownload(state, file_id)) {
                d->state = Download::State::kDownloading;
                update = d->update;
            }
            name = DownloadFileName(song);
            const auto record = records.find(file_id);
            if (update && record != records.end()) name = rex::string::to_path(record->second.file_name);
            if (update) name += content::kPendingSuffix;
        }
        REXLOG_INFO("RhythmVerse: {} {} - {} ({})", update ? "updating" : "downloading", song.artist,
                    song.title, song.file_id);
        std::vector<fs::path> files;
        const std::string error = DownloadOne(song, folder, name, files);
        if (error.empty()) {
            REXLOG_INFO("RhythmVerse: downloaded {} - {}", song.artist, song.title);
        } else {
            REXLOG_WARN("RhythmVerse: couldn't download {} - {}: {}", song.artist, song.title, error);
        }
        {
            std::lock_guard lock(state.files_mutex);
            state.files_stale = true;
        }
        if (error.empty()) {
            // what was downloaded, to tell when there's a newer version
            state.records.Change(folder, [&](DownloadRecords& kept, CheckState&) {
                if (update) {
                    DownloadRecord& record = kept[song.file_id];
                    record.pending_hash = VersionOf(song);
                    record.latest = song;
                } else {
                    kept[song.file_id] = {
                        .file_name = rex::string::PathToUTF8(files.front().filename()),
                        .hash = VersionOf(song),
                        .pending_hash = {},
                        .downloaded = NowSeconds(),
                        .latest = song,
                    };
                }
                return true;
            });
        }
        {
            std::lock_guard lock(state.mutex);
            if (Download* d = FindDownload(state, song.file_id)) {
                d->state = error.empty() ? Download::State::kDone : Download::State::kFailed;
                d->error = error;
            }
        }
        // for the game to take it in (live_content.h); an update waits for the
        // next launch
        if (error.empty() && !update) {
            if (finished.empty()) first_finished = std::chrono::steady_clock::now();
            finished.insert(finished.end(), files.begin(), files.end());
            if (std::chrono::steady_clock::now() - first_finished >= kMaxAnnounceWait) announce();
        }
    }
    // after the lock: AddLivePackages waits for the first scan and reads the
    // files. A download queued meanwhile starts its own worker, which tells
    // the game separately. When band3 is closing, AddLivePackages adds nothing.
    announce();
}

// a while, or less once band3 is closing (false) or, with `until_asked`, once
// the page asks for a check
bool Wait(std::chrono::seconds time, bool until_asked) {
    auto& state = TheState();
    constexpr std::chrono::milliseconds kStep{200};
    for (std::chrono::milliseconds waited{0}; waited < time; waited += kStep) {
        if (state.stopping) return false;
        if (until_asked) {
            std::lock_guard lock(state.mutex);
            if (state.check_asked) return true;
        }
        std::this_thread::sleep_for(kStep);
    }
    return !state.stopping;
}

// the check's end: how far it read when it got to the end, why not when it
// failed, or neither when there was nothing to ask
void EndCheck(const std::optional<CheckState>& check, const std::string& error) {
    auto& state = TheState();
    size_t updates = 0;
    state.records.Change(DownloadFolder(), [&](DownloadRecords& records, CheckState& kept) {
        if (check) kept = *check;
        for (const auto& [file_id, record] : records) {
            if (RecordUpdate(file_id, records) == UpdateState::kAvailable) updates++;
        }
        return check.has_value();
    });
    {
        std::lock_guard lock(state.mutex);
        state.check_thread = false;
        state.checking = false;
        state.check_asked = false;
        state.check_error = error;
    }
    if (!error.empty()) {
        REXLOG_WARN("RhythmVerse: couldn't check for updates: {}", error);
    } else if (check) {
        REXLOG_INFO("RhythmVerse: checked for updates, {} available", updates);
    }
}

// RhythmVerse's uploads, the most recently updated first, back to what the
// records need (FeedStop), noting the versions of those band3 downloaded
void CheckWork() {
    auto& state = TheState();
    bool asked;
    {
        std::lock_guard lock(state.mutex);
        asked = state.check_asked;
    }
    if (!asked && !Wait(kCheckDelay, true)) return EndCheck(std::nullopt, {});
    {
        std::lock_guard lock(state.mutex);
        asked = state.check_asked;
    }
    const fs::path folder = DownloadFolder();
    const DownloadRecords records = state.records.Current(folder);
    const CheckState check = state.records.Check();
    const auto stop = FeedStop(records, check);
    if (!stop || (!asked && check.at && NowSeconds() - check.at < kCheckInterval)) {
        return EndCheck(std::nullopt, {});
    }
    {
        std::lock_guard lock(state.mutex);
        state.checking = true;
        state.check_error.clear();
    }
    int64_t newest = check.through;
    for (int32_t page = 1;; page++) {
        if (page > 1 && !Wait(kCheckPause, false)) return EndCheck(std::nullopt, {});
        const SearchRequest request = UpdateFeed(page);
        const web::Reply reply = web::PostForm(request.url, request.form);
        if (!reply.error.empty()) return EndCheck(std::nullopt, "couldn't reach RhythmVerse: " + reply.error);
        if (reply.status != 200) {
            return EndCheck(std::nullopt, "RhythmVerse answered " + std::to_string(reply.status));
        }
        const auto result = ParseSearch(reply.body);
        if (!result) return EndCheck(std::nullopt, "RhythmVerse's reply wasn't one band3 can read");
        for (const Song& song : result->songs) newest = std::max(newest, song.updated);
        state.records.Change(folder, [&](DownloadRecords& kept, CheckState&) {
            return NoteLatest(kept, result->songs);
        });
        if (FeedReachedBack(result->songs, *stop) || int64_t{page} * request.page_size >= result->total) {
            break;
        }
        if (page == kMaxCheckPages) {
            REXLOG_WARN("RhythmVerse: the update check stopped after {} pages", page);
            break;
        }
    }
    EndCheck(CheckState{newest, NowSeconds()}, {});
}

bool Known(std::string_view file_id) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    return state.known.contains(std::string(file_id));
}

// An upload no search has found, looked for as LookupSearches says: the
// requests go one at a time across band3, kCheckPause apart, as RhythmVerse's
// API isn't band3's to load
Lookup LookUp(std::string_view file_id, const SongHint& hint) {
    static std::mutex lookup_mutex;
    static std::chrono::steady_clock::time_point last{};
    std::lock_guard lock(lookup_mutex);
    const auto ask = [&](const SearchRequest& request) -> std::optional<std::string> {
        const auto wait = last + kCheckPause - std::chrono::steady_clock::now();
        if (wait > std::chrono::steady_clock::duration::zero()) std::this_thread::sleep_for(wait);
        if (TheState().stopping) return std::nullopt;
        web::Reply reply = web::PostForm(request.url, request.form);
        last = std::chrono::steady_clock::now();
        if (reply.error.empty() && reply.status == 200) return std::move(reply.body);
        REXLOG_WARN("RhythmVerse: couldn't look up {}: {}", file_id,
                    reply.error.empty() ? "it answered " + std::to_string(reply.status) : reply.error);
        return std::nullopt;
    };
    // what's found is worth keeping: the next request may be for one of them
    const Lookup lookup = LookUpFile(file_id, hint.title, hint.artist, ask, Remember);
    if (lookup.song) {
        REXLOG_INFO("RhythmVerse: found {} ({} - {})", file_id, lookup.song->artist, lookup.song->title);
    } else if (lookup.answered) {
        REXLOG_WARN("RhythmVerse: found nothing with the file ID {} ({} - {})", file_id, hint.artist,
                    hint.title);
    }
    return lookup;
}

}

fs::path DownloadFolder() {
    const auto folders = paths::SplitList(REXCVAR_GET(content_folders));
    if (folders.empty()) return {};
    return paths::Resolve(folders.front(), IniAnchor()) / "rhythmverse";
}

void Remember(const std::vector<Song>& songs) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    for (const Song& song : songs) {
        if (state.known.insert_or_assign(song.file_id, song).second) {
            state.known_order.push_back(song.file_id);
        }
    }
    // the oldest go, so the page's latest results stay downloadable; queued
    // ones stay, since the download thread looks them up
    for (size_t tries = state.known_order.size();
         state.known.size() > kMaxRemembered && tries > 0; tries--) {
        std::string id = std::move(state.known_order.front());
        state.known_order.pop_front();
        if (std::ranges::find(state.queue, id) != state.queue.end()) {
            state.known_order.push_back(std::move(id));
            continue;
        }
        state.known.erase(id);
    }
}

QueueResult QueueDownload(std::string_view file_id, bool update, const SongHint* hint) {
    if (!ValidFileId(file_id)) return QueueResult::kUnknown;
    if (hint && !update && !Known(file_id)) {
        const Lookup lookup = LookUp(file_id, *hint);
        if (!lookup.answered) return QueueResult::kUnreachable;
        // again, in case so many were found that it was forgotten
        if (lookup.song) Remember({*lookup.song});
    }
    const fs::path folder = DownloadFolder();
    // listed before the lock: the folders may be on a slow drive
    LocalSongs local;
    local.files = LocalFiles();
    local.records = TheState().records.Current(folder);

    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    auto it = state.known.find(std::string(file_id));
    // an update goes by the latest version the record has seen: the update
    // check finds songs no search has
    if (update) {
        const auto record = local.records.find(std::string(file_id));
        if (record != local.records.end() && record->second.latest) {
            const auto [at, added] = state.known.insert_or_assign(record->first, *record->second.latest);
            if (added) state.known_order.push_back(record->first);
            it = at;
        }
    }
    if (it == state.known.end()) return QueueResult::kUnknown;
    const Song& song = it->second;
    if (song.download_url.empty()) return QueueResult::kNotHosted;
    if (folder.empty()) return QueueResult::kNoFolder;
    Download* d = FindDownload(state, file_id);
    if (d && (d->state == Download::State::kQueued || d->state == Download::State::kDownloading)) {
        return QueueResult::kQueued;
    }
    if (update) {
        if (UpdateOf(song, local.records) != UpdateState::kAvailable) return QueueResult::kNoUpdate;
    } else if (IsDownloaded(song, local)) {
        return QueueResult::kHave;
    }
    // a failed one is tried again
    if (!d) {
        state.downloads.push_back(Download{song.file_id, song.title, song.artist});
        d = &state.downloads.back();
        d->song_id = song.song_id;
    }
    d->update = update;
    d->state = Download::State::kQueued;
    d->received = 0;
    d->total = song.size;
    d->error.clear();
    state.queue.push_back(song.file_id);
    if (!state.working && !state.stopping) {
        state.working = true;
        std::thread(Work).detach();
    }
    return QueueResult::kQueued;
}

DownloadRecords Records() { return TheState().records.Current(DownloadFolder()); }

void NoteSeen(const std::vector<Song>& songs) {
    TheState().records.Change(DownloadFolder(), [&](DownloadRecords& records, CheckState&) {
        return NoteLatest(records, songs);
    });
}

void CheckForUpdates(bool at_launch) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!at_launch) state.check_asked = true;
    if (state.check_thread || state.stopping) return;
    state.check_thread = true;
    std::thread(CheckWork).detach();
}

UpdateCheckStatus CheckStatus() {
    auto& state = TheState();
    const int64_t checked = state.records.Check().at;
    std::lock_guard lock(state.mutex);
    return {state.checking, checked, state.check_error};
}

std::vector<Download> Downloads() {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    return state.downloads;
}

std::set<std::pair<std::string, int64_t>> LocalFiles() {
    auto& state = TheState();
    std::lock_guard lock(state.files_mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!state.files_stale && now - state.files_time < kListingAge) return state.files;

    std::set<std::pair<std::string, int64_t>> files;
    std::set<fs::path> paths;
    std::vector<std::string> problems;
    for (const auto& entry : paths::SplitList(REXCVAR_GET(content_folders))) {
        const fs::path folder = paths::Resolve(entry, IniAnchor());
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        for (const fs::directory_entry& file : content::ListFiles(folder, problems)) {
            if (content::IsSetAside(file.path())) continue;
            const uintmax_t size = file.file_size(ec);
            if (ec) continue;
            files.emplace(LowerAscii(rex::string::PathToUTF8(file.path().filename())),
                          static_cast<int64_t>(size));
            paths.insert(file.path());
        }
    }
    // a folder that couldn't be listed this time may still have what the last
    // listing had, which mustn't be downloaded again: that stays until every
    // folder can be
    if (!problems.empty()) {
        for (const std::string& problem : problems) REXLOG_WARN("RhythmVerse: couldn't list {}", problem);
        files.insert(state.files.begin(), state.files.end());
        paths.insert(state.paths.begin(), state.paths.end());
    }
    // files copied in by hand (or, at the first listing, since the content
    // scan): the game takes in packages among them (live_content.h), which
    // reads only the ones it doesn't know
    std::vector<fs::path> added;
    std::ranges::set_difference(paths, state.paths, std::back_inserter(added));
    if (!added.empty()) {
        std::thread([added = std::move(added)] { content::AddLivePackages(added); }).detach();
    }
    state.paths = std::move(paths);
    state.files = std::move(files);
    state.files_time = now;
    state.files_stale = false;
    return state.files;
}

void StopDownloads() {
    TheState().stopping = true;
    content::StopLiveContent();
}

}
