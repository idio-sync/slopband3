#include "drop_runner.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <SDL3/SDL_thread.h>
#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "clonehero_import.h"
#include "content_import.h"
#include "game_song_list.h"
#include "header_cache.h"
#include "live_content.h"
#include "package_songs.h"
#include "src/config.h"
#include "src/Launcher/config_file.h"
#include "src/notices.h"
#include "src/Render/native_view.h"
#include "src/settings.h"

namespace band3::content::drop {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

// a drop that takes longer says it's being done
constexpr auto kSayAfter = std::chrono::seconds(1);

struct Job {
    uint64_t id = 0;
    std::vector<fs::path> paths;
    std::string content_folders;
    fs::path user_data;
    Choice choice = Choice::kAsk;
};
struct Asked {
    Job job;
    Question question;
};
struct Answered {
    Asked asked;
    Reply reply;
    std::optional<std::string> used;
};

// leaked, as live_content's Scan: the thread may still be stopping when band3
// quits
struct Runner {
    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool busy = false;
    std::atomic<bool> stopping{false};
    fs::path config;
    uint64_t next_id = 1;
    std::deque<Job> jobs;
    std::deque<Answered> answers;
    std::vector<Asked> asked;
    // results kept until the song's over
    std::vector<notices::Notice> held;
    Status status;
};

Runner& TheRunner() {
    static Runner* runner = new Runner;
    return *runner;
}

std::string Utf8(const fs::path& path) { return rex::string::PathToUTF8(path); }

bool Playing() { return render::InSong(); }

// the drop's reads and writes after the game's own while a song's on
void YieldToSong() {
#ifdef _WIN32
    thread_local bool yielding = false;
    if (const bool playing = Playing(); playing != yielding) {
        yielding = playing;
        SetThreadPriority(GetCurrentThread(), playing ? THREAD_MODE_BACKGROUND_BEGIN : THREAD_MODE_BACKGROUND_END);
    }
#endif
}

// for one drop: asked often as it's done, so it's also where the player is
// told it takes a while
class Progress {
public:
    explicit Progress(uint64_t id) : key_("drop " + std::to_string(id)) {}
    const std::string& key() const { return key_; }
    bool Stop() {
        if (TheRunner().stopping) return true;
        YieldToSong();
        if (!said_ && Clock::now() - start_ > kSayAfter && !Playing()) {
            said_ = true;
            const Message message = StartMessage();
            notices::Post({.key = key_, .title = message.title, .line = message.line});
        }
        return false;
    }

private:
    std::string key_;
    Clock::time_point start_ = Clock::now();
    bool said_ = false;
};

void AddSongs(Library& library, const std::vector<DtaSong>& songs) {
    for (const DtaSong& song : songs) {
        if (song.song_id) library.song_ids.insert(song.song_id);
    }
}

// the songs of the game's own disc, which are in no package. Its list has the
// packages' it had last time too, by origin, so those are taken out.
void AddDiscSongs(Library& library, const std::set<int32_t>& packaged) {
    for (const ListedSong& song : LastGameSongs()) {
        if (song.origin == "rb3" && song.song_id && !packaged.contains(song.song_id)) {
            library.song_ids.insert(song.song_id);
        }
    }
}

// the running game's library: band3's packages and their songs, once read
Library GameLibrary(Progress& progress) {
    Library library;
    while (!LiveContentScanned()) {
        if (progress.Stop()) return library;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    PackageSongsSnapshot snapshot = CurrentPackageSongs();
    while (snapshot.status.reading) {
        if (progress.Stop()) return library;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        snapshot = CurrentPackageSongs();
    }
    std::map<std::string, const PackageSongs*> songs;
    for (const PackageSongs& package : snapshot.packages) songs[package.path] = &package;
    for (const Package& package : LivePackages()) {
        KnownPackage known{package.path};
        if (const auto it = songs.find(Utf8(package.path)); it != songs.end()) {
            known.songs = std::max<size_t>(it->second->songs.size(), 1);
            AddSongs(library, it->second->songs);
        }
        library.packages.emplace(package.header.content_id, std::move(known));
    }
    AddDiscSongs(library, library.song_ids);
    return library;
}

// the same before the game runs: the folders' files, by what the last scan
// remembers of them (nothing there is renamed, as a scan would)
Library LauncherLibrary(const std::vector<fs::path>& folders, const fs::path& user_data, Progress& progress) {
    Library library;
    HeaderCache cache;
    cache.Load(user_data / "band3_package_headers.bin");
    std::map<std::string, PackageSongs> read;
    std::set<int32_t> packaged;
    for (PackageSongs& package : PackageSongsNow(std::chrono::milliseconds(0))) {
        for (const DtaSong& song : package.songs) packaged.insert(song.song_id);
        read[package.path] = std::move(package);
    }
    for (const fs::path& folder : folders) {
        std::vector<std::string> problems;
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        for (const fs::directory_entry& file : ListFiles(folder, problems)) {
            if (progress.Stop()) return library;
            std::error_code size_ec, time_ec;
            const HeaderCache::Stamp stamp{file.file_size(size_ec),
                                           int64_t(file.last_write_time(time_ec).time_since_epoch().count())};
            if (size_ec || time_ec || stamp.size < kHeaderBytes || IsSetAside(file.path())) continue;
            std::optional<PackageHeader> header;
            if (const auto known = cache.Find(file.path(), stamp)) {
                header = known->header;
            } else if (auto package = ReadPackage(file.path(), kRb3TitleIds)) {
                header = std::move(package->header);
            }
            if (!header || std::ranges::find(kRb3TitleIds, header->title_id) == std::end(kRb3TitleIds)) continue;
            const auto last = read.find(Utf8(file.path()));
            const std::vector<DtaSong> songs = last != read.end() && last->second.size == int64_t(stamp.size)
                                                   ? last->second.songs
                                                   : SongsIn(file.path());
            AddSongs(library, songs);
            library.packages.emplace(header->content_id, KnownPackage{file.path(), std::max<size_t>(songs.size(), 1)});
        }
        for (const std::string& problem : problems) REXLOG_WARN("Dropped songs: {}", problem);
    }
    packaged.insert(library.song_ids.begin(), library.song_ids.end());
    AddDiscSongs(library, packaged);
    return library;
}

Conversion WhenConverted(const fs::path& user_data) {
    switch (clonehero::WhyWaiting(user_data)) {
        case clonehero::Blocker::kPaused: return Conversion::kPaused;
        case clonehero::Blocker::kNeedsAnswer: return Conversion::kNeedsAnswer;
        case clonehero::Blocker::kDeclined: return Conversion::kDeclined;
        case clonehero::Blocker::kUnsupported: return Conversion::kUnsupported;
        default: return LiveContentStarted() ? Conversion::kRunning : Conversion::kAtStart;
    }
}

void Tell(const Message& message, const std::string& key) {
    auto& runner = TheRunner();
    REXLOG_INFO("Dropped songs: {}: {}{}{}", message.title, message.line, message.detail.empty() ? "" : " ", message.detail);
    std::lock_guard lock(runner.mutex);
    runner.status.line = message.line;
    runner.held.push_back({.key = key, .title = message.title, .line = message.line, .detail = message.detail,
                           .error = message.problem});
}

// what waited for the song to end; the mutex held
void PostHeld(Runner& runner) {
    if (runner.held.empty() || Playing()) return;
    for (notices::Notice& notice : std::exchange(runner.held, {})) notices::Post(std::move(notice));
}

// true when it's done; false when the player is asked first
bool DoJob(Job job) {
    auto& runner = TheRunner();
    Progress progress(job.id);
    Places places;
    places.content_folders = ContentFolders(job.content_folders);
    places.own_folders = content_import::ImportedSongFolders(job.user_data);
    places.own_folders.push_back(clonehero::SongsFolder(job.user_data));
    places.user_data = job.user_data;
    places.stop = [&] { return progress.Stop(); };
    places.free_space = [](const fs::path& folder) -> std::optional<uint64_t> {
        std::error_code ec;
        const fs::space_info space = fs::space(folder, ec);
        return ec || space.available == uintmax_t(-1) ? std::nullopt : std::optional<uint64_t>(space.available);
    };
    places.library = [&] {
        if (LiveContentStarted()) return GameLibrary(progress);
        std::vector<fs::path> folders = places.content_folders;
        folders.insert(folders.end(), places.own_folders.begin(), places.own_folders.end());
        return LauncherLibrary(folders, job.user_data, progress);
    };
    if (!places.content_folders.empty()) CleanLeftovers(places.content_folders.front() / fs::path(kAddedFolder));

    const Report report = AddDrop(job.paths, job.choice, places);
    if (runner.stopping) return true;
    if (!report.ask.empty()) {
        Question question{job.id, report.ask, AskMessage(report.ask, LiveContentStarted())};
        REXLOG_INFO("Dropped songs: asking about {}", question.text.line);
        std::lock_guard lock(runner.mutex);
        runner.asked.push_back({std::move(job), std::move(question)});
        return false;
    }
    for (const std::string& line : report.log) REXLOG_INFO("Dropped songs: {}", line);
    for (const std::string& problem : report.problems) REXLOG_WARN("Dropped songs: {}", problem);
    if (report.names.size() > 3) {
        std::string names;
        for (const std::string& name : report.names) names += (names.empty() ? "" : ", ") + name;
        REXLOG_INFO("Dropped songs: added {}", names);
    }
    // the game may have started since; before that its own scan finds them
    if (LiveContentStarted()) {
        if (!report.packages.empty()) AddLivePackages(report.packages);
        if (report.converting) clonehero::LookAgain(places.content_folders.front());
    }
    Tell(ResultMessage(report, report.converting ? WhenConverted(job.user_data) : Conversion::kRunning), progress.key());
    std::lock_guard lock(runner.mutex);
    runner.status.added = report.added;
    runner.status.converting = report.converting;
    runner.status.already = report.already;
    runner.status.versions = report.versions;
    runner.status.failed = report.failed;
    return true;
}

// adds the folders to content_folders in band3.toml, for the next start; "" or
// why not
std::string UseFolders(const std::vector<fs::path>& folders, const fs::path& config) {
    const auto source = rex::cvar::GetFlagSource("content_folders");
    if (source == rex::cvar::Source::kCommandLine || source == rex::cvar::Source::kEnvironment) {
        return "The song folders are set by how band3 was started, so they can't be changed here.";
    }
    std::string list = REXCVAR_GET(content_folders);
    for (const fs::path& folder : folders) {
        std::error_code ec;
        const auto has = [&](const fs::path& other) { return fs::equivalent(other, folder, ec); };
        if (std::ranges::any_of(ContentFolders(list), has)) continue;
        if (!list.empty()) list += '|';
        list += Utf8(folder);
    }
    const launcher::ConfigEdit edits[] = {{"content_folders", launcher::ConfigValue(list)}};
    const launcher::SaveResult saved = launcher::SaveConfigFile(config, edits);
    if (!saved.ok) return "The folder couldn't be added: " + saved.error;
    // so saving the settings in game keeps it; the content scan is over, so
    // nothing reads the folder before the next start
    rex::cvar::SetFlagByName("content_folders", list);
    return {};
}

bool DoAnswer(Answered answer) {
    Job& job = answer.asked.job;
    const std::vector<fs::path>& folders = answer.asked.question.folders;
    if (answer.reply == Reply::kCancel) {
        REXLOG_INFO("Dropped songs: cancelled");
        return true;
    }
    if (answer.reply == Reply::kCopy) {
        job.choice = Choice::kCopy;
        return DoJob(std::move(job));
    }
    const std::string problem = answer.used ? *answer.used : UseFolders(folders, TheRunner().config);
    Tell(problem.empty() ? UsedMessage(folders, LiveContentStarted())
                         : Message{.title = "Folder not added", .line = problem, .problem = true},
         "drop folder " + std::to_string(job.id));
    // and the rest of the drop
    std::erase_if(job.paths, [&](const fs::path& path) { return std::ranges::find(folders, path) != folders.end(); });
    return job.paths.empty() || DoJob(std::move(job));
}

void Work() {
    auto& runner = TheRunner();
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    if (const auto folders = ContentFolders(REXCVAR_GET(content_folders)); !folders.empty()) {
        if (const size_t cleaned = CleanLeftovers(folders.front() / fs::path(kAddedFolder))) {
            REXLOG_INFO("Dropped songs: deleted {} left half copied by an earlier run", cleaned);
        }
    }
    std::unique_lock lock(runner.mutex);
    for (;;) {
        runner.busy = false;
        runner.cv.notify_all();
        PostHeld(runner);
        const auto ready = [&] { return runner.stopping || !runner.jobs.empty() || !runner.answers.empty(); };
        if (runner.held.empty()) {
            runner.cv.wait(lock, ready);
        } else if (!runner.cv.wait_for(lock, std::chrono::seconds(1), ready)) {
            continue;
        }
        if (runner.stopping) return;
        runner.busy = true;
        bool done = false;
        if (!runner.answers.empty()) {
            Answered answer = std::move(runner.answers.front());
            runner.answers.pop_front();
            lock.unlock();
            done = DoAnswer(std::move(answer));
        } else {
            Job job = std::move(runner.jobs.front());
            runner.jobs.pop_front();
            lock.unlock();
            done = DoJob(std::move(job));
        }
        lock.lock();
        if (done) runner.status.done++;
    }
}

}  // namespace

void Start(fs::path config) {
    auto& runner = TheRunner();
    {
        std::lock_guard lock(runner.mutex);
        if (runner.started) return;
        runner.started = true;
        runner.config = std::move(config);
    }
    std::thread([] {
        Work();
        auto& runner = TheRunner();
        std::lock_guard lock(runner.mutex);
        runner.busy = false;
        runner.cv.notify_all();
    }).detach();
}

void Stop() {
    auto& runner = TheRunner();
    std::unique_lock lock(runner.mutex);
    runner.stopping = true;
    runner.cv.notify_all();
    // it stops between pieces of a file; what it can't clean up by then the
    // next start does
    runner.cv.wait_for(lock, std::chrono::milliseconds(500), [&] { return !runner.busy; });
}

void Drop(std::vector<fs::path> paths) {
    auto& runner = TheRunner();
    if (paths.empty()) return;
    REXLOG_INFO("Dropped songs: {} dropped, {} first", paths.size(), Utf8(paths.front()));
    std::lock_guard lock(runner.mutex);
    if (!runner.started || runner.stopping) return;
    runner.jobs.push_back({runner.next_id++, std::move(paths), REXCVAR_GET(content_folders), UserDataRoot()});
    runner.cv.notify_all();
}

std::optional<Question> Pending() {
    if (Playing()) return std::nullopt;
    auto& runner = TheRunner();
    std::lock_guard lock(runner.mutex);
    if (runner.asked.empty()) return std::nullopt;
    return runner.asked.front().question;
}

void Answer(uint64_t id, Reply reply, std::optional<std::string> used) {
    auto& runner = TheRunner();
    std::lock_guard lock(runner.mutex);
    const auto asked = std::ranges::find(runner.asked, id, [](const Asked& a) { return a.question.id; });
    if (asked == runner.asked.end()) return;
    runner.answers.push_back({std::move(*asked), reply, std::move(used)});
    runner.asked.erase(asked);
    runner.cv.notify_all();
}

Status CurrentStatus() {
    auto& runner = TheRunner();
    std::lock_guard lock(runner.mutex);
    Status status = runner.status;
    status.waiting = runner.jobs.size() + runner.answers.size();
    status.busy = runner.busy;
    status.asking = !runner.asked.empty();
    return status;
}

}
