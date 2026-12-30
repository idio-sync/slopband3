#include "clonehero_import.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "content_import.h"
#include "content_import_fetch.h"
#include "content_import_runtime.h"
#include "live_content.h"
#include "package_songs.h"
#include "save_import.h"
#include "src/notices.h"

namespace band3::content::clonehero {

namespace fs = std::filesystem;
namespace ci = band3::content_import;

namespace {

// New packages are handed to the game at most this often: each hand-over is
// one of the game's content refreshes, and a library of thousands converting
// shouldn't keep the Music Library refreshing (the downloads' rescans are
// once a minute too, song_downloads.cpp's LocalFiles)
constexpr auto kAddEvery = std::chrono::seconds(60);

// leaked, as live_content's Scan: a conversion thread may still be stopping
// when band3 quits
struct Service {
    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool stopping = false;
    bool kicked = false;
    bool notice_posted = false;
    fs::path user_data;
    std::vector<fs::path> folders;
    Status status;
    std::atomic<bool> cancel{false};
};

Service& TheService() {
    static Service* service = new Service;
    return *service;
}

std::string Utf8(const fs::path& p) { return rex::string::PathToUTF8(p); }

fs::path LatestLog(const fs::path& user_data) {
    std::error_code ec;
    const fs::path logs = user_data / "logs";
    const std::string prefix = "import_" + std::string(kGame) + "_";
    fs::path best;
    for (fs::directory_iterator it(logs, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = Utf8(it->path().filename());
        if (name.starts_with(prefix) && name.ends_with(".log") &&
            (best.empty() || it->path().filename() > best.filename())) {
            best = it->path();
        }
    }
    return best;
}

std::string WriteFile(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return "couldn't write " + Utf8(path);
    out.write(text.data(), std::streamsize(text.size()));
    return out ? std::string() : "couldn't write " + Utf8(path);
}

// the songs in the player's library, but not band3's conversions (the converter
// knows its own from its manifest), for its duplicate check. Waits for the
// packages' songs to be read however long that takes (a big library on a slow
// drive), rather than check against none; nullopt if conversion stops first.
std::optional<ci::ExistingSongs> Library(const fs::path& user_data, const std::atomic<bool>& cancel) {
    std::vector<PackageSongs> packages;
    for (;;) {
        PackageSongsSnapshot snapshot = CurrentPackageSongs();
        if (!snapshot.status.reading) {
            packages = std::move(snapshot.packages);
            break;
        }
        if (cancel.load()) return std::nullopt;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    ci::ExistingSongs songs;
    const std::string own = Utf8(SongsFolder(user_data));
    for (const PackageSongs& package : packages) {
        if (package.path.starts_with(own)) continue;
        for (const DtaSong& song : package.songs) {
            if (song.song_id != 0) songs.song_ids.insert(song.song_id);
            if (!song.shortname.empty()) {
                std::string lower = song.shortname;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                               [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
                songs.shortnames.insert(lower);
            }
        }
    }
    return songs;
}

void Update(const std::function<void(Status&)>& change) {
    auto& service = TheService();
    std::lock_guard lock(service.mutex);
    change(service.status);
}

// the counts the manifest gives, with what was found
void Recount(const fs::path& user_data, const std::vector<FoundSong>& found, bool found_known) {
    const Manifest manifest = ReadManifest(user_data);
    const ConversionPlan plan = PlanConversion(found, manifest, user_data);
    const size_t converted = BuiltCount(manifest, user_data);
    auto left_out = LeftOut(manifest);
    Update([&](Status& s) {
        s.found_known = found_known;
        s.found = found.size();
        s.converted = converted;
        s.left_out = std::move(left_out);
        s.waiting = plan.convert.size();
        s.next_start = plan.next_start.size();
    });
}

// the files in `files` that are packages, to the game, now
void AddToGame(std::vector<fs::path>& files) {
    if (files.empty()) return;
    const size_t added = AddLivePackages(files);
    REXLOG_INFO("Clone Hero songs: {} of {} new packages handed to the game", added, files.size());
    files.clear();
}

// looks for the songs and converts what needs it: once, until something
// changes (Pause, the player's answer)
void RunOnce(const fs::path& user_data, const std::vector<fs::path>& folders) {
    auto& service = TheService();
    Update([](Status& s) {
        s.looking = true;
        s.problem.clear();
        s.blocker = Blocker::kNone;
    });
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::string> problems;
    const std::vector<FoundSong> found = FindSongs(folders, Folder(user_data), &problems);
    for (const auto& problem : problems) REXLOG_WARN("Clone Hero songs: {}", problem);
    const Manifest manifest = ReadManifest(user_data);
    const ConversionPlan plan = PlanConversion(found, manifest, user_data);
    REXLOG_INFO("Clone Hero songs: {} found in {} ms; {} to convert, {} up to date, {} changed (converted again "
                "at the next start)",
                found.size(),
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                    .count(),
                plan.convert.size(), plan.up_to_date, plan.next_start.size());
    Recount(user_data, found, true);
    Update([](Status& s) { s.looking = false; });
    if (plan.convert.empty()) return;

    const Settings settings = ReadSettings(user_data);
    Update([&](Status& s) { s.settings = settings; });
    if (settings.paused) {
        REXLOG_INFO("Clone Hero songs: paused, so {} wait", plan.convert.size());
        Update([](Status& s) { s.blocker = Blocker::kPaused; });
        return;
    }
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    const auto scripts = ci::FindScriptsParent(rex::platform::GetExecutableFolder());
    if (!artifact || !scripts) {
        const std::string why = !artifact ? "Content Import has no converter for this platform"
                                          : "band3's content_import scripts are missing";
        REXLOG_WARN("Clone Hero songs: {} aren't converted: {}", plan.convert.size(), why);
        Update([&](Status& s) {
            s.blocker = Blocker::kUnsupported;
            s.problem = why;
        });
        return;
    }
    auto python = ci::FindInstalledPython(user_data, *artifact);
    Update([&](Status& s) {
        s.runtime_ready = python.has_value();
        s.runtime_bytes = artifact->TotalDownloadBytes();
        s.runtime_source = artifact->source;
    });
    if (!python) {
        if (settings.consent == Consent::kUnasked) {
            REXLOG_INFO("Clone Hero songs: {} wait for the player to agree to the converter's download",
                        plan.convert.size());
            Update([](Status& s) { s.blocker = Blocker::kNeedsAnswer; });
            bool post = false;
            {
                std::lock_guard lock(service.mutex);
                post = !service.notice_posted;
                service.notice_posted = true;
            }
            if (post) {
                const size_t n = plan.convert.size();
                band3::notices::Post({
                    .key = "clonehero songs",
                    .title = "Clone Hero and YARG songs",
                    .line = std::to_string(n) + (n == 1 ? " song" : " songs") +
                            " found. Settings > Content Import asks before downloading what converts them.",
                });
            }
            return;
        }
        if (settings.consent == Consent::kNo) {
            REXLOG_INFO("Clone Hero songs: {} left out: the converter's download was declined", plan.convert.size());
            Update([](Status& s) { s.blocker = Blocker::kDeclined; });
            return;
        }
        REXLOG_INFO("Clone Hero songs: downloading the converter's runtime");
        Update([&](Status& s) {
            s.downloading = true;
            s.received = 0;
            s.download_total = int64_t(artifact->TotalDownloadBytes());
        });
        fs::path py;
        const std::string err = ci::EnsurePinnedRuntime(
            user_data, &py,
            [&service](int64_t received, int64_t total) {
                Update([&](Status& s) {
                    s.received = received;
                    s.download_total = total;
                });
                return !service.cancel.load();
            },
            &service.cancel);
        Update([](Status& s) { s.downloading = false; });
        if (service.cancel.load()) return;
        if (!err.empty()) {
            REXLOG_WARN("Clone Hero songs: couldn't download the converter's runtime: {}", err);
            Update([&](Status& s) {
                s.blocker = Blocker::kProblem;
                s.problem = "Couldn't download the converter: " + err;
            });
            return;
        }
        python = py;
        Update([](Status& s) { s.runtime_ready = true; });
    }

    Update([&](Status& s) {
        s.converting = true;
        s.done = 0;
        s.total = int(plan.convert.size());
        s.item.clear();
    });
    const auto library = Library(user_data, service.cancel);
    if (!library) {
        Update([](Status& s) { s.converting = false; });
        if (ReadSettings(user_data).paused) Update([](Status& s) { s.blocker = Blocker::kPaused; });
        return;
    }
    const std::string skip_problem = WriteFile(SkipSongsPath(user_data), ci::FormatSkipSongsJson(*library));
    const std::string songs_problem = WriteFile(RequestPath(user_data), FormatSongsJson(plan.convert));
    if (!skip_problem.empty() || !songs_problem.empty()) {
        const std::string why = skip_problem.empty() ? songs_problem : skip_problem;
        REXLOG_WARN("Clone Hero songs: {}", why);
        Update([&](Status& s) {
            s.converting = false;
            s.blocker = Blocker::kProblem;
            s.problem = why;
        });
        return;
    }

    const fs::path log_path = ci::ImportLogPath(user_data, kGame, save_import::NowStamp());
    Update([&](Status& s) { s.last_log = log_path; });
    REXLOG_INFO("Clone Hero songs: converting {}; log {}", plan.convert.size(), Utf8(log_path));
    std::vector<fs::path> batch;
    auto last_add = std::chrono::steady_clock::time_point{};
    ci::RunnerCall call;
    call.python_exe = *python;
    call.scripts_parent = *scripts;
    call.args = {
        "clonehero",
        "--songs", Utf8(RequestPath(user_data)),
        "--out", Utf8(Folder(user_data)),
        "--skip-songs", Utf8(SkipSongsPath(user_data)),
        // songs convert side by side (it scales nearly linearly), at below
        // normal priority, but on at most half the cores so the game keeps its own
        "--jobs", std::to_string(ConverterJobs(std::thread::hardware_concurrency())),
    };
    call.log_path = log_path;
    call.below_normal_priority = true;
    call.end_with_parent = true;
    call.cancel = &service.cancel;
    call.on_event = [&](const ci::RunnerEvent& ev) {
        if (ev.stage == "start") {
            Update([&](Status& s) { s.total = ev.total; });
        } else if (ev.stage == "progress") {
            Update([&](Status& s) {
                s.done = ev.done;
                s.total = ev.total;
                const fs::path p = SourcePath(ev.item);
                s.item = Utf8(p.filename());
            });
        } else if (ev.stage == "song_done") {
            ManifestEntry entry;
            entry.package = ev.package;
            const fs::path package = PackagePath(user_data, entry);
            if (package.empty()) {
                REXLOG_WARN("Clone Hero songs: the converter's package {} isn't in {}", ev.package,
                            Utf8(SongsFolder(user_data)));
                return;
            }
            batch.push_back(package);
            Update([](Status& s) {
                s.converted++;
                if (s.waiting) s.waiting--;
            });
            const auto now = std::chrono::steady_clock::now();
            if (now - last_add >= kAddEvery) {
                AddToGame(batch);
                last_add = now;
            }
        } else if (ev.stage == "song_failed" || ev.stage == "song_skipped") {
            const bool failed = ev.stage == "song_failed";
            const std::string reason = failed ? ev.error : ev.skipped_reason;
            REXLOG_WARN("Clone Hero songs: {} {}: {}", ev.item, failed ? "couldn't be converted" : "left out", reason);
            Update([&](Status& s) {
                const fs::path p = SourcePath(ev.item);
                LeftOutSong song;
                song.title = ev.name.empty() ? Utf8(p.filename()) : (ev.artist.empty() ? ev.name : ev.artist + " - " + ev.name);
                song.reason = reason.empty() ? (failed ? "couldn't be converted" : "skipped") : reason;
                song.source = ev.item;
                s.left_out.push_back(std::move(song));
                if (s.waiting) s.waiting--;
            });
        }
    };
    const ci::RunnerResult result = ci::RunImportCommand(call);
    AddToGame(batch);
    std::error_code ec;
    fs::remove(RequestPath(user_data), ec);
    fs::remove(SkipSongsPath(user_data), ec);
    Update([](Status& s) {
        s.converting = false;
        s.item.clear();
    });
    Recount(user_data, found, true);
    if (result.cancelled) {
        REXLOG_INFO("Clone Hero songs: conversion stopped");
        if (ReadSettings(user_data).paused) Update([](Status& s) { s.blocker = Blocker::kPaused; });
        return;
    }
    if (!result.error.empty()) {
        REXLOG_WARN("Clone Hero songs: the converter stopped: {} (see {})", result.error, Utf8(log_path));
        Update([&](Status& s) {
            s.blocker = Blocker::kProblem;
            s.problem = result.error;
        });
        return;
    }
    if (result.done_event) {
        REXLOG_INFO("Clone Hero songs: {} converted, {} couldn't be, {} skipped", result.done_event->built,
                    result.done_event->failed_count, result.done_event->skipped_count);
    }
}

void Worker() {
    auto& service = TheService();
    for (;;) {
        fs::path user_data;
        std::vector<fs::path> folders;
        {
            std::lock_guard lock(service.mutex);
            user_data = service.user_data;
            folders = service.folders;  // LookAgain adds to them
        }
        RunOnce(user_data, folders);
        std::unique_lock lock(service.mutex);
        service.cv.wait(lock, [&] { return service.stopping || service.kicked; });
        if (service.stopping) return;
        service.kicked = false;
        service.cancel = false;
    }
}

void Kick() {
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        if (!service.started) return;
        service.kicked = true;
    }
    service.cv.notify_all();
}

}  // namespace

void PrepareAtStartup(const fs::path& user_data, const std::vector<fs::path>& content_folders) {
    if (user_data.empty()) return;
    std::error_code ec;
    if (!fs::is_directory(Folder(user_data), ec)) return;
    // another band3's converter may be writing packages into this folder now
    const ConvertLock lock(user_data);
    if (!lock.held()) {
        REXLOG_WARN("Clone Hero songs: another band3 is converting into {}, so nothing there is deleted now",
                    Utf8(Folder(user_data)));
        return;
    }
    Settings settings = ReadSettings(user_data);
    bool manifest_read = false;
    Manifest manifest = ReadManifest(user_data, &manifest_read);
    if (!manifest_read) {
        REXLOG_WARN("Clone Hero songs: {} couldn't be read; packages no entry names are kept",
                    Utf8(ManifestPath(user_data)));
    }
    // changed songs' old packages go only when they'll be converted again now
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    const bool converting = !settings.paused && artifact && ci::FindInstalledPython(user_data, *artifact) &&
                            ci::FindScriptsParent(rex::platform::GetExecutableFolder());
    StartupPlan plan = PlanStartup(manifest, content_folders, converting, settings.rebuild_pending);
    // a package a stopped converter wrote but didn't record: deleted before the
    // game lists it, and its song is converted again
    plan.remove_strays = manifest_read;
    size_t removed = 0;
    const std::string problem = ApplyStartup(user_data, manifest, plan, &removed);
    if (!problem.empty()) REXLOG_WARN("Clone Hero songs: {}", problem);
    if (plan.rebuild_all) {
        REXLOG_INFO("Clone Hero songs: Rebuild all: {} files deleted, every song is converted again", removed);
        settings.rebuild_pending = false;
        if (std::string err = WriteSettings(user_data, settings); !err.empty()) {
            REXLOG_WARN("Clone Hero songs: {}", err);
        }
    } else if (!plan.drop.empty() || removed) {
        REXLOG_INFO("Clone Hero songs: {} gone from the content folders and {} changed: {} files deleted (with "
                    "unfinished or unrecorded packages)",
                    plan.orphans, plan.changed, removed);
    }
}

void StartAfterScan(const fs::path& user_data, std::vector<fs::path> content_folders) {
    if (user_data.empty()) return;
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        if (service.started || service.stopping) return;
        service.started = true;
        service.user_data = user_data;
        // with those LookAgain gave already
        for (auto& folder : service.folders) {
            if (std::ranges::find(content_folders, folder) == content_folders.end()) {
                content_folders.push_back(std::move(folder));
            }
        }
        service.folders = std::move(content_folders);
        service.status.in_game = true;
        service.status.settings = ReadSettings(user_data);
        service.status.last_log = LatestLog(user_data);
    }
    std::thread(Worker).detach();
}

void LookAgain(const fs::path& folder) {
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        if (std::ranges::find(service.folders, folder) == service.folders.end()) service.folders.push_back(folder);
        service.notice_posted = true;
    }
    Kick();
}

Blocker WhyWaiting(const fs::path& user_data) {
    const Settings settings = ReadSettings(user_data);
    if (settings.paused) return Blocker::kPaused;
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    if (!artifact || !ci::FindScriptsParent(rex::platform::GetExecutableFolder())) return Blocker::kUnsupported;
    if (ci::FindInstalledPython(user_data, *artifact)) return Blocker::kNone;
    if (settings.consent == Consent::kUnasked) return Blocker::kNeedsAnswer;
    return settings.consent == Consent::kNo ? Blocker::kDeclined : Blocker::kNone;
}

void Stop() {
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        service.stopping = true;
    }
    service.cancel = true;
    service.cv.notify_all();
}

Status CurrentStatus(const fs::path& user_data) {
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        if (service.started) return service.status;
    }
    Status status;
    if (user_data.empty()) return status;
    const Manifest manifest = ReadManifest(user_data);
    status.converted = BuiltCount(manifest, user_data);
    status.left_out = LeftOut(manifest);
    status.settings = ReadSettings(user_data);
    if (const auto artifact = ci::PinnedRuntimeForCurrentPlatform()) {
        status.runtime_ready = ci::FindInstalledPython(user_data, *artifact).has_value();
        status.runtime_bytes = artifact->TotalDownloadBytes();
        status.runtime_source = artifact->source;
    }
    status.last_log = LatestLog(user_data);
    return status;
}

std::string SetPaused(const fs::path& user_data, bool paused) {
    Settings settings = ReadSettings(user_data);
    settings.paused = paused;
    if (std::string err = WriteSettings(user_data, settings); !err.empty()) return err;
    auto& service = TheService();
    {
        std::lock_guard lock(service.mutex);
        service.status.settings = settings;
        if (paused && service.status.converting) service.status.blocker = Blocker::kPaused;
    }
    REXLOG_INFO("Clone Hero songs: {}", paused ? "paused" : "going on");
    if (paused) {
        service.cancel = true;
    } else {
        Kick();
    }
    return {};
}

std::string SetConsent(const fs::path& user_data, bool yes) {
    Settings settings = ReadSettings(user_data);
    settings.consent = yes ? Consent::kYes : Consent::kNo;
    if (std::string err = WriteSettings(user_data, settings); !err.empty()) return err;
    {
        auto& service = TheService();
        std::lock_guard lock(service.mutex);
        service.status.settings = settings;
        if (!yes && service.status.blocker == Blocker::kNeedsAnswer) service.status.blocker = Blocker::kDeclined;
    }
    REXLOG_INFO("Clone Hero songs: the converter's download {}", yes ? "agreed to" : "declined");
    if (yes) Kick();
    return {};
}

std::string RequestRebuildAll(const fs::path& user_data, bool rebuild) {
    Settings settings = ReadSettings(user_data);
    settings.rebuild_pending = rebuild;
    if (std::string err = WriteSettings(user_data, settings); !err.empty()) return err;
    auto& service = TheService();
    std::lock_guard lock(service.mutex);
    service.status.settings = settings;
    return {};
}

}  // namespace band3::content::clonehero
