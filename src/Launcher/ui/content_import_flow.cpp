#include "content_import_flow.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <thread>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include "src/Content/content_import_fetch.h"
#include "src/Content/save_import.h"
#include "src/Launcher/game_search.h"

namespace band3::launcher::ui {

namespace ci = band3::content_import;
namespace fs = std::filesystem;

namespace {

constexpr uint64_t kEstimatedSongsBytesRb1 = 2600ull << 20;
constexpr uint64_t kEstimatedSongsBytesRb2 = 3800ull << 20;

std::string DisplayNameForGame(std::string_view game) {
    if (game == "rb1") return "Rock Band";
    if (game == "rb2") return "Rock Band 2";
    if (game == "gh2") return "Guitar Hero II";
    if (game == "gh3") return "Guitar Hero III";
    return std::string(game);
}

std::vector<ci::TypeSpec> SpecsForGame(std::string_view game) {
    ci::TypeSpec songs;
    songs.id = "songs";
    songs.recipe_version = 1;
    songs.estimated_bytes = game == "rb1" ? kEstimatedSongsBytesRb1 : kEstimatedSongsBytesRb2;
    songs.estimated_seconds = game == "rb1" ? 120 : 180;
    return {songs};
}

std::string FormatMb(uint64_t bytes) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f MB", double(bytes) / (1024.0 * 1024.0));
    return buf;
}

std::string FormatGb(uint64_t bytes) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f GB", double(bytes) / (1024.0 * 1024.0 * 1024.0));
    return buf;
}

std::string FormatDuration(int seconds) {
    if (seconds < 0) seconds = 0;
    const int mins = seconds / 60;
    const int secs = seconds % 60;
    char buf[32];
    if (mins > 0) {
        std::snprintf(buf, sizeof(buf), "%dm %02ds", mins, secs);
    } else {
        std::snprintf(buf, sizeof(buf), "%ds", secs);
    }
    return buf;
}

std::string ShortLeaf(const std::string& path) {
    const fs::path p = rex::to_path(path);
    const fs::path leaf = p.filename().empty() ? p.parent_path().filename() : p.filename();
    const std::string name = rex::path_to_utf8(leaf.empty() ? p : leaf);
    if (name.size() <= 32) return name;
    return name.substr(0, 29) + "...";
}

std::string StampDate(const std::string& stamp) {
    if (stamp.size() >= 10) return stamp.substr(0, 10);
    return stamp;
}

std::filesystem::path FindLatestLog(const fs::path& user_data, std::string_view game) {
    std::error_code ec;
    const fs::path logs = user_data / "logs";
    if (!fs::is_directory(logs, ec)) return {};
    const std::string prefix = "import_" + std::string(game) + "_";
    fs::path best;
    for (const auto& e : fs::directory_iterator(logs, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string name = rex::path_to_utf8(e.path().filename());
        if (name.starts_with(prefix) && name.ends_with(".log")) {
            if (best.empty() || e.path().filename() > best.filename()) best = e.path();
        }
    }
    return best;
}

}  // namespace

struct ContentImportFlow::Job {
    enum class Kind { kRuntime, kIdentify, kBuild };
    Kind kind = Kind::kBuild;

    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    std::mutex mutex;
    std::string title;
    std::string active_game;
    std::string stage_line;
    std::string detail_line;
    int item_done = 0;
    int item_total = 0;
    int64_t dl_received = 0;
    int64_t dl_total = 0;

    // Results (read once done == true)
    std::string error;
    bool cancelled = false;
    std::vector<ci::CopyInfo> identified;
    std::filesystem::path picked_path;

    struct GameBuildOutcome {
        std::string game;
        int built = 0;
        int skipped = 0;
        int failed = 0;
        bool staged_for_restart = false;
        std::filesystem::path log_path;
        std::vector<std::filesystem::path> added_song_files;
        std::string error;
    };
    std::vector<GameBuildOutcome> outcomes;
};

ContentImportFlow::ContentImportFlow(ContentImportHost host) : host_(std::move(host)) {}

ContentImportFlow::~ContentImportFlow() {
    if (job_) job_->cancel.store(true);
}

void ContentImportFlow::Refresh() {
    const fs::path folder = host_.user_data_root ? host_.user_data_root() : fs::path();
    if (!loaded_ || folder != folder_) {
        folder_ = folder;
        Reload();
    }
    PollJob();
}

void ContentImportFlow::Reload() {
    loaded_ = true;
    entries_.clear();
    pending_ = folder_.empty() ? ci::PendingState{} : ci::ReadPending(folder_);
    if (folder_.empty()) return;

    std::error_code ec;
    for (std::string_view game : ci::GameLayerOrder()) {
        if (game != "rb1" && game != "rb2") continue;
        const auto m = ci::ReadGameManifest(folder_, game);
        if (!m) continue;
        GameEntry entry;
        entry.game = std::string(game);
        entry.manifest = *m;
        entry.copy_exists = !m->copy.path.empty() && fs::exists(rex::to_path(m->copy.path), ec);
        std::optional<ci::PendingOpKind> pend;
        for (const auto& op : pending_.ops) {
            if (op.game == game) pend = op.kind;
        }
        entry.status = ci::EvaluateStatus(entry.manifest, SpecsForGame(game), "", "",
                                          entry.copy_exists, pend);
        entry.last_log = FindLatestLog(folder_, game);
        entries_.push_back(std::move(entry));
    }
}

bool ContentImportFlow::IsRunning() const {
    return job_ && !job_->done.load(std::memory_order_acquire);
}

const ContentImportFlow::GameEntry* ContentImportFlow::EntryAt(int game_index) const {
    if (game_index < 0 || size_t(game_index) >= entries_.size()) return nullptr;
    return &entries_[size_t(game_index)];
}

ContentImportFlow::GameEntry* ContentImportFlow::EntryAt(int game_index) {
    if (game_index < 0 || size_t(game_index) >= entries_.size()) return nullptr;
    return &entries_[size_t(game_index)];
}

std::vector<std::string> ContentImportFlow::PendingGames() const {
    std::vector<std::string> out;
    for (const auto& e : entries_) {
        const auto it = e.manifest.types.find("songs");
        if (it == e.manifest.types.end() || !it->second.enabled) continue;
        if (!e.copy_exists) continue;
        if (e.status.kind == ci::GameStatusKind::kNotImported ||
            e.status.kind == ci::GameStatusKind::kNewerBuildAvailable ||
            e.status.kind == ci::GameStatusKind::kLastImportFailed) {
            out.push_back(e.game);
        }
    }
    return out;
}

std::string ContentImportFlow::ProgressSummary() const {
    if (!job_) return "";
    std::lock_guard lock(job_->mutex);
    if (job_->kind == Job::Kind::kRuntime) {
        if (job_->dl_total > 0) {
            return "Downloading Python: " + FormatMb(uint64_t(job_->dl_received)) + " / " +
                   FormatMb(uint64_t(job_->dl_total));
        }
        return job_->stage_line.empty() ? "Preparing Python runtime..." : job_->stage_line;
    }
    if (job_->kind == Job::Kind::kIdentify) return "Scanning copy...";
    if (job_->item_total > 0) {
        return "Importing songs " + std::to_string(job_->item_done) + "/" +
               std::to_string(job_->item_total);
    }
    return job_->stage_line.empty() ? "Starting import..." : job_->stage_line;
}

float ContentImportFlow::ProgressFraction() const {
    if (!job_) return 0.0f;
    std::lock_guard lock(job_->mutex);
    if (job_->kind == Job::Kind::kRuntime && job_->dl_total > 0) {
        return std::clamp(float(job_->dl_received) / float(job_->dl_total), 0.0f, 1.0f);
    }
    if (job_->item_total > 0) {
        return std::clamp(float(job_->item_done) / float(job_->item_total), 0.0f, 1.0f);
    }
    return 0.0f;
}

void ContentImportFlow::FillRowOptions(RowOptions& options) const {
    options.content_import = !folder_.empty();
    options.import_groups.clear();
    const bool running = IsRunning();
    std::string active_game;
    if (running) {
        std::lock_guard lock(job_->mutex);
        active_game = job_->active_game;
    }

    for (const auto& e : entries_) {
        ImportRowGroup grp;
        const std::string name =
            e.manifest.copy.display_name.empty() ? DisplayNameForGame(e.game) : e.manifest.copy.display_name;
        grp.header = name + " \xC2\xB7 " + ShortLeaf(e.manifest.copy.path);

        if (running && active_game == e.game) {
            grp.status = ProgressSummary();
            grp.action_label = "View progress";
        } else {
            switch (e.status.kind) {
            case ci::GameStatusKind::kNotImported:
                grp.status = "Not imported yet.";
                grp.action_label = "Import";
                break;
            case ci::GameStatusKind::kUpToDate: {
                const auto it = e.manifest.types.find("songs");
                std::string detail = "Imported";
                if (it != e.manifest.types.end()) {
                    if (!it->second.built_time.empty()) detail += " " + StampDate(it->second.built_time);
                    detail += " \xC2\xB7 " + std::to_string(it->second.items_built.size()) + " songs";
                    if (!it->second.items_skipped.empty()) {
                        detail += " (" + std::to_string(it->second.items_skipped.size()) + " skipped)";
                    }
                    if (!it->second.items_failed.empty()) {
                        detail += " (" + std::to_string(it->second.items_failed.size()) + " failed)";
                    }
                }
                grp.status = detail + " \xC2\xB7 up to date.";
                grp.action_label = "Rebuild / Remove";
                break;
            }
            case ci::GameStatusKind::kNewerBuildAvailable:
                grp.status = "Newer importer available (Songs). Rebuild to update.";
                grp.action_label = "Rebuild / Remove";
                break;
            case ci::GameStatusKind::kCopyNotFound:
                grp.status = "Not found at " + e.manifest.copy.path + ": pick it again.";
                grp.action_label = "Pick again / Remove";
                break;
            case ci::GameStatusKind::kLastImportFailed:
                grp.status = "Last import failed: " + e.status.detail;
                grp.action_label = "Retry / Remove";
                break;
            case ci::GameStatusKind::kPendingApply:
                grp.status = e.status.detail + ".";
                grp.action_label = "Restart / Options";
                break;
            }
        }
        grp.type_labels = {"Songs"};
        options.import_groups.push_back(std::move(grp));
    }
    options.import_all = !running && PendingGames().size() >= 2;
}

std::string ContentImportFlow::AddCopyValue() const {
    if (IsRunning() && job_->kind == Job::Kind::kIdentify) return "Scanning...";
    return "Pick";
}

std::string ContentImportFlow::ImportAllValue() const {
    const size_t n = PendingGames().size();
    return n == 1 ? "1 game" : std::to_string(n) + " games";
}

std::string ContentImportFlow::TypeValue(int encoded_index) const {
    const GameEntry* e = EntryAt(encoded_index >> 8);
    if (!e) return "Off";
    const auto it = e->manifest.types.find("songs");
    return (it != e->manifest.types.end() && it->second.enabled) ? "On" : "Off";
}

std::string ContentImportFlow::ActionValue(int game_index) const {
    const GameEntry* e = EntryAt(game_index);
    if (!e) return "";
    if (IsRunning()) {
        std::lock_guard lock(job_->mutex);
        if (job_->active_game == e->game) return "Open";
    }
    if (e->status.kind == ci::GameStatusKind::kNotImported) return "Import";
    return "Options";
}

std::string ContentImportFlow::AddCopyAbout() const {
    return "Pick a Games on Demand folder, an Xbox 360 .iso disc image, or an extracted copy of "
           "Rock Band 1 or 2. A folder holding several copies adds them all at once. Nothing is "
           "searched on your drives without asking.";
}

std::string ContentImportFlow::ImportAllAbout() const {
    return "Imports every added copy that hasn't been imported yet or has a newer recipe available.";
}

std::string ContentImportFlow::TypeAbout(int encoded_index) const {
    const GameEntry* e = EntryAt(encoded_index >> 8);
    const std::string name = e ? DisplayNameForGame(e->game) : "Rock Band";
    return "Imports " + name +
           "'s disc songs into band3's library as individual packages. Songs you already have "
           "in your song folders (such as an official export pack) are skipped automatically.";
}

std::string ContentImportFlow::ActionAbout(int game_index) const {
    const GameEntry* e = EntryAt(game_index);
    if (!e) return "";
    std::string about = "Source: " + e->manifest.copy.path;
    if (!e->manifest.copy.title_id.empty()) about += " (Title ID " + e->manifest.copy.title_id + ")";
    about += ".";
    if (host_.where == Where::kInGame) {
        about += "\n\nIn game, new disc songs appear in Quickplay right away without restarting. "
                 "Rebuilding or removing an existing import applies at the next start.";
    }
    if (!pending_.last_problem.empty()) {
        about += "\n\nLast start couldn't apply a pending change: " + pending_.last_problem;
    }
    return about;
}

void ContentImportFlow::AddCopy() {
    Refresh();
    if (IsRunning()) {
        ShowProgressBox();
        return;
    }
    Box box;
    box.title = "Add an Xbox 360 copy";
    box.lines = {"Pick a Games on Demand folder, a .iso disc image, or an extracted disc folder.",
                 "A folder holding several copies adds all of them at once."};
    box.options = {"Browse drives and folders", "Choose a folder\xE2\x80\xA6",
                   "Choose an .iso\xE2\x80\xA6", "Cancel"};
    box.cancel = 3;
    box.chosen = [this](int choice) {
        if (choice == 0) {
            OpenDriveBrowser(std::nullopt);
        } else if (choice == 1 && host_.pick_folder) {
            host_.pick_folder();
        } else if (choice == 2 && host_.pick_file) {
            host_.pick_file();
        }
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::OpenDriveBrowser(std::optional<fs::path> folder) {
    Box box;
    struct Entry {
        enum Kind { kUseHere, kUp, kDir, kIso, kCancel } kind;
        fs::path path;
    };
    auto items = std::make_shared<std::vector<Entry>>();

    if (!folder) {
        box.title = "Pick a drive or folder";
        box.lines = {"Browse to your Rock Band 1 or 2 copy (GoD folder, .iso, or extracted disc)."};
        for (const fs::path& root : SearchRoots()) {
            box.options.push_back(DescribeRoot(root));
            box.details.push_back(rex::path_to_utf8(root));
            items->push_back({Entry::kDir, root});
        }
        box.options.push_back("Cancel");
        box.details.push_back("");
        items->push_back({Entry::kCancel, {}});
        box.cancel = int(box.options.size()) - 1;
    } else {
        box.title = rex::path_to_utf8(folder->filename().empty() ? *folder : folder->filename());
        box.lines = {rex::path_to_utf8(*folder)};

        box.options.push_back("Use this folder");
        box.details.push_back("Scan this folder for Rock Band 1 / 2 copies");
        items->push_back({Entry::kUseHere, *folder});

        const fs::path parent = folder->parent_path();
        box.options.push_back("Up one folder");
        box.details.push_back(parent == *folder ? "Back to drives" : rex::path_to_utf8(parent));
        items->push_back({Entry::kUp, parent == *folder ? fs::path() : parent});

        constexpr size_t kMaxShown = 14;
        size_t shown = 0;
        for (const fs::path& iso : ListDiscImages(*folder)) {
            if (shown++ >= kMaxShown) break;
            box.options.push_back(rex::path_to_utf8(iso.filename()));
            box.details.push_back("Disc image (.iso)");
            items->push_back({Entry::kIso, iso});
        }
        for (const fs::path& sub : ListFolders(*folder)) {
            if (shown++ >= kMaxShown) break;
            box.options.push_back(rex::path_to_utf8(sub.filename()) + "/");
            box.details.push_back("Folder");
            items->push_back({Entry::kDir, sub});
        }
        box.options.push_back("Cancel");
        box.details.push_back("");
        items->push_back({Entry::kCancel, {}});
        box.cancel = int(box.options.size()) - 1;
    }

    box.chosen = [this, items](int choice) {
        if (choice < 0 || size_t(choice) >= items->size()) return;
        const Entry& e = (*items)[size_t(choice)];
        switch (e.kind) {
        case Entry::kUseHere:
        case Entry::kIso:
            Picked(e.path);
            break;
        case Entry::kUp:
            OpenDriveBrowser(e.path.empty() ? std::nullopt : std::optional<fs::path>(e.path));
            break;
        case Entry::kDir:
            OpenDriveBrowser(e.path);
            break;
        case Entry::kCancel:
            break;
        }
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::Picked(const fs::path& path) {
    Refresh();
    if (path.empty()) return;
    if (IsRunning()) {
        if (host_.note) host_.note("Wait for the current import to finish first", false);
        return;
    }
    EnsureRuntimeThen([this, path] { StartIdentify(path); });
}

void ContentImportFlow::ToggleType(int encoded_index) {
    Refresh();
    if (IsRunning()) return;
    GameEntry* e = EntryAt(encoded_index >> 8);
    if (!e) return;
    auto& rec = e->manifest.types["songs"];
    rec.enabled = !rec.enabled;
    const std::string err = ci::WriteManifest(ci::ManifestPath(folder_, e->game), e->manifest);
    if (!err.empty() && host_.note) {
        host_.note(err, false);
    }
    Reload();
}

void ContentImportFlow::ActivateGameAction(int game_index) {
    Refresh();
    const GameEntry* e = EntryAt(game_index);
    if (!e) return;

    if (IsRunning()) {
        ShowProgressBox();
        return;
    }

    if (e->status.kind == ci::GameStatusKind::kNotImported) {
        ConfirmAndStartBuild({e->game});
        return;
    }

    const std::string game = e->game;
    const std::string name = DisplayNameForGame(game);
    const fs::path last_log = e->last_log;
    const bool copy_exists = e->copy_exists;
    const bool pending = e->status.kind == ci::GameStatusKind::kPendingApply;

    Box box;
    box.title = name;
    box.lines = {e->manifest.copy.path};

    std::vector<std::function<void()>> actions;
    if (pending && host_.restart) {
        box.options.push_back("Restart band3 now");
        actions.push_back([this] { host_.restart(); });
    }
    if (copy_exists) {
        box.options.push_back("Rebuild songs");
        actions.push_back([this, game] { ConfirmAndStartBuild({game}); });
    } else {
        box.options.push_back("Pick copy again\xE2\x80\xA6");
        actions.push_back([this] { AddCopy(); });
    }
    if (!last_log.empty() && host_.open_log) {
        box.options.push_back("Open last log");
        actions.push_back([this, last_log] { host_.open_log(last_log); });
    }
    box.options.push_back("Remove");
    actions.push_back([this, game] {
        for (const auto& entry : entries_) {
            if (entry.game == game) {
                AskRemove(entry);
                return;
            }
        }
    });
    box.options.push_back("Back");
    actions.push_back([] {});
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [actions = std::move(actions)](int choice) {
        if (choice >= 0 && size_t(choice) < actions.size()) actions[size_t(choice)]();
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::ImportAll() {
    Refresh();
    if (IsRunning()) {
        ShowProgressBox();
        return;
    }
    const auto games = PendingGames();
    if (games.empty()) return;
    ConfirmAndStartBuild(games);
}

void ContentImportFlow::EnsureRuntimeThen(std::function<void()> after_ready) {
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    if (!artifact) {
        if (host_.show_box) {
            host_.show_box(Box{.title = "Not available on this platform",
                               .lines = {"Content Import does not have a pinned Python runtime for this platform."},
                               .options = {"OK"},
                               .cancel = 0});
        }
        return;
    }
    if (ci::FindInstalledPython(folder_, *artifact).has_value()) {
        after_ready();
        return;
    }

    Box box;
    box.title = "Download Python runtime";
    box.lines = {
        "Content Import needs a one-time download of Python " + artifact->python_version + " (" +
            FormatMb(artifact->size) + " from " + artifact->source + ").",
        "band3 verifies its SHA-256 and keeps it in your user data folder.",
    };
    box.options = {"Download and continue", "Cancel"};
    box.cancel = 1;
    box.chosen = [this, after_ready = std::move(after_ready)](int choice) mutable {
        if (choice == 0) StartRuntimeDownload(std::move(after_ready));
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::StartRuntimeDownload(std::function<void()> after_ready) {
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    if (!artifact) return;

    auto job = std::make_shared<Job>();
    job->kind = Job::Kind::kRuntime;
    job->title = "Downloading Python runtime";
    job->stage_line = "Connecting to " + artifact->source + "...";
    job->dl_total = int64_t(artifact->size);
    job_ = job;
    after_runtime_ready_ = std::move(after_ready);
    ShowProgressBox();

    const fs::path user_data = folder_;
    std::thread([job, user_data] {
        fs::path py;
        const std::string err = ci::EnsurePinnedRuntime(
            user_data, &py,
            [job](int64_t received, int64_t total) {
                std::lock_guard lock(job->mutex);
                job->dl_received = received;
                job->dl_total = total;
                if (total > 0 && received >= total) {
                    job->stage_line = "Verifying and unpacking Python...";
                }
                return !job->cancel.load();
            },
            &job->cancel);
        job->error = err;
        job->cancelled = job->cancel.load();
        job->done.store(true, std::memory_order_release);
    }).detach();
}

void ContentImportFlow::StartIdentify(const fs::path& path) {
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    const auto python_exe = artifact ? ci::FindInstalledPython(folder_, *artifact) : std::nullopt;
    const auto scripts = ci::FindScriptsParent(rex::filesystem::GetExecutableFolder());
    if (!python_exe || !scripts) {
        if (host_.show_box) {
            host_.show_box(Box{
                .title = "Importer not ready",
                .lines = {!scripts ? "Could not find band3's content_import scripts folder."
                                   : "Pinned Python runtime is not installed."},
                .options = {"OK"},
                .cancel = 0,
            });
        }
        return;
    }

    auto job = std::make_shared<Job>();
    job->kind = Job::Kind::kIdentify;
    job->title = "Checking Xbox 360 copy";
    job->stage_line = "Inspecting " + ShortLeaf(rex::path_to_utf8(path)) + "...";
    job->picked_path = path;
    job_ = job;
    ShowProgressBox();

    const fs::path py = *python_exe;
    const fs::path sc = *scripts;
    std::thread([job, py, sc, path] {
        ci::RunnerCall call;
        call.python_exe = py;
        call.scripts_parent = sc;
        call.args = {"identify", rex::path_to_utf8(path)};
        call.below_normal_priority = true;
        call.cancel = &job->cancel;
        const ci::RunnerResult res = ci::RunImportCommand(call);
        if (res.cancelled) {
            job->cancelled = true;
        } else if (!res.error.empty()) {
            job->error = res.error;
        } else if (res.identify_event) {
            job->identified = res.identify_event->copies;
        } else {
            job->error = "Importer did not return copy information";
        }
        job->done.store(true, std::memory_order_release);
    }).detach();
}

void ContentImportFlow::ConfirmAndStartBuild(const std::vector<std::string>& games) {
    std::vector<std::string> enabled_games;
    uint64_t required = 0;
    std::vector<std::string> untested;
    for (const std::string& g : games) {
        for (const auto& e : entries_) {
            if (e.game != g) continue;
            const auto it = e.manifest.types.find("songs");
            if (it == e.manifest.types.end() || !it->second.enabled) continue;
            enabled_games.push_back(g);
            required += (g == "rb1") ? kEstimatedSongsBytesRb1 : kEstimatedSongsBytesRb2;
            if (!e.manifest.copy.tested) untested.push_back(DisplayNameForGame(g));
        }
    }
    if (enabled_games.empty()) {
        if (host_.note) host_.note("Turn on Songs before importing", false);
        return;
    }

    const ci::DiskSpaceCheck disk = ci::CheckDiskSpace(folder_, required);
    if (!disk.ok) {
        if (host_.show_box) {
            host_.show_box(Box{
                .title = "Not enough disk space",
                .lines = {"Importing needs about " + FormatGb(required) + " free on the user data drive (" +
                          FormatGb(disk.available_bytes) + " available)."},
                .options = {"OK"},
                .cancel = 0,
            });
        }
        return;
    }

    auto launch = [this, enabled_games] { EnsureRuntimeThen([this, enabled_games] { StartBuild(enabled_games); }); };

    if (!untested.empty() && host_.show_box) {
        std::string names;
        for (size_t i = 0; i < untested.size(); ++i) {
            if (i) names += " and ";
            names += untested[i];
        }
        Box box;
        box.title = "Untested disc version";
        box.lines = {
            names + " has a disc fingerprint that wasn't on the tested list.",
            "It will likely still import cleanly, and the fingerprint is recorded in the log.",
        };
        box.options = {"Import anyway", "Cancel"};
        box.cancel = 1;
        box.chosen = [launch = std::move(launch)](int choice) {
            if (choice == 0) launch();
        };
        host_.show_box(std::move(box));
        return;
    }
    launch();
}

void ContentImportFlow::StartBuild(const std::vector<std::string>& games) {
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    const auto python_exe = artifact ? ci::FindInstalledPython(folder_, *artifact) : std::nullopt;
    const auto scripts = ci::FindScriptsParent(rex::filesystem::GetExecutableFolder());
    if (!artifact || !python_exe || !scripts) {
        if (host_.note) host_.note("Importer runtime or scripts are missing", false);
        return;
    }

    // Snapshot manifests + content folders on UI thread before spawning worker.
    struct Target {
        std::string game;
        ci::Manifest manifest;
        bool had_existing_songs = false;
    };
    std::vector<Target> targets;
    std::error_code ec;
    for (const std::string& g : games) {
        for (const auto& e : entries_) {
            if (e.game == g) {
                const bool has_songs = fs::is_directory(ci::GameFolder(folder_, g) / "songs", ec);
                targets.push_back({g, e.manifest, has_songs});
                break;
            }
        }
    }
    if (targets.empty()) return;

    const std::vector<fs::path> content_folders =
        host_.content_folders ? host_.content_folders() : std::vector<fs::path>{};
    const bool in_game = host_.where == Where::kInGame;
    const fs::path user_data = folder_;
    const fs::path py = *python_exe;
    const fs::path sc = *scripts;
    const std::string lock_hash = artifact->lock_hash;

    auto job = std::make_shared<Job>();
    job->kind = Job::Kind::kBuild;
    job->title = targets.size() == 1 ? ("Importing " + DisplayNameForGame(targets[0].game))
                                     : "Importing Rock Band content";
    job->active_game = targets[0].game;
    job->stage_line = "Checking existing song library...";
    job_ = job;
    ShowProgressBox();

    std::thread([job, targets = std::move(targets), content_folders, in_game, user_data, py, sc,
                 lock_hash] {
        // Scan player's existing content_folders once so already-owned exports are skipped.
        const ci::ExistingSongs existing =
            ci::CollectExistingSongs(content_folders, ci::ImportsRoot(user_data));
        const fs::path skip_file = ci::ImportsRoot(user_data) / "skip_songs.tmp.json";
        std::error_code ec;
        fs::create_directories(skip_file.parent_path(), ec);
        {
            std::ofstream out(skip_file, std::ios::binary | std::ios::trunc);
            const std::string skip_json = ci::FormatSkipSongsJson(existing);
            out.write(skip_json.data(), std::streamsize(skip_json.size()));
        }

        const int jobs_arg = in_game ? 1 : 2;

        for (const auto& target : targets) {
            if (job->cancel.load()) break;
            const std::string stamp = save_import::NowStamp();
            const fs::path log_path = ci::ImportLogPath(user_data, target.game, stamp);
            const fs::path staged = ci::StagingFolder(user_data, target.game);
            fs::remove_all(staged, ec);
            fs::create_directories(staged, ec);

            {
                std::lock_guard lock(job->mutex);
                job->active_game = target.game;
                job->title = "Importing " + DisplayNameForGame(target.game);
                job->stage_line = "Reading disc catalog...";
                job->detail_line.clear();
                job->item_done = 0;
                job->item_total = 0;
            }

            ci::RunnerCall call;
            call.python_exe = py;
            call.scripts_parent = sc;
            call.args = {
                "build",
                "--copy", target.manifest.copy.path,
                "--game", target.game,
                "--types", "songs",
                "--out", rex::path_to_utf8(staged),
                "--skip-songs", rex::path_to_utf8(skip_file),
                "--jobs", std::to_string(jobs_arg),
            };
            call.log_path = log_path;
            call.below_normal_priority = in_game;
            call.cancel = &job->cancel;
            call.on_event = [job](const ci::RunnerEvent& ev) {
                std::lock_guard lock(job->mutex);
                if (ev.stage == "progress") {
                    job->item_done = ev.done;
                    job->item_total = ev.total;
                    job->stage_line = "Songs " + std::to_string(ev.done) + "/" + std::to_string(ev.total);
                    job->detail_line = ev.item;
                    if (!ev.skipped_reason.empty()) job->detail_line += " (skipped)";
                    if (!ev.error.empty()) job->detail_line += " (failed)";
                } else if (ev.stage == "type_start") {
                    job->stage_line = "Importing songs...";
                }
            };

            const ci::RunnerResult res = ci::RunImportCommand(call);
            Job::GameBuildOutcome outcome;
            outcome.game = target.game;
            outcome.log_path = log_path;

            if (res.cancelled) {
                fs::remove_all(staged, ec);
                job->cancelled = true;
                break;
            }

            if (!res.done_event || !res.error.empty()) {
                fs::remove_all(staged, ec);
                outcome.error = res.error.empty() ? "Import failed (see log)" : res.error;
                ci::Manifest failed_m = target.manifest;
                failed_m.last_error = outcome.error;
                failed_m.last_error_time = stamp;
                ci::WriteManifest(ci::ManifestPath(user_data, target.game), failed_m);
                job->outcomes.push_back(std::move(outcome));
                continue;
            }

            // Build updated manifest inside staged folder.
            ci::Manifest next = target.manifest;
            if (res.done_event->copy) next.copy = *res.done_event->copy;
            next.runtime_lock_hash = lock_hash;
            next.last_error.clear();
            next.last_error_time.clear();
            if (const auto it = res.done_event->type_summaries.find("songs");
                it != res.done_event->type_summaries.end()) {
                ci::TypeRecord rec;
                rec.enabled = true;
                rec.recipe_version = it->second.recipe_version;
                rec.built_time = stamp;
                rec.items_built = it->second.built;
                rec.items_skipped = it->second.skipped;
                rec.items_failed = it->second.failed;
                rec.files = it->second.files;
                outcome.built = int(rec.items_built.size());
                outcome.skipped = int(rec.items_skipped.size());
                outcome.failed = int(rec.items_failed.size());
                next.types["songs"] = std::move(rec);
            }

            const std::string write_err = ci::WriteManifest(staged / "manifest.json", next);
            if (!write_err.empty()) {
                fs::remove_all(staged, ec);
                outcome.error = write_err;
                job->outcomes.push_back(std::move(outcome));
                continue;
            }

            // Launcher swaps immediately. In game: a fresh songs-only import swaps
            // immediately and hot-adds via AddLivePackages; a rebuild over an
            // already-listed songs folder stages for next restart.
            if (in_game && target.had_existing_songs) {
                const std::string st_err = ci::StagePendingSwap(user_data, target.game);
                if (!st_err.empty()) {
                    outcome.error = st_err;
                } else {
                    outcome.staged_for_restart = true;
                }
            } else {
                const std::string sw_err = ci::SwapStagedLayer(user_data, target.game);
                if (!sw_err.empty()) {
                    outcome.error = sw_err;
                } else if (in_game) {
                    const fs::path live_root = ci::GameFolder(user_data, target.game);
                    if (const auto it = next.types.find("songs"); it != next.types.end()) {
                        for (const auto& f : it->second.files) {
                            outcome.added_song_files.push_back(live_root / rex::to_path(f.path));
                        }
                    }
                }
            }
            job->outcomes.push_back(std::move(outcome));
        }

        fs::remove(skip_file, ec);
        job->done.store(true, std::memory_order_release);
    }).detach();
}

void ContentImportFlow::ShowProgressBox() {
    if (!job_ || !host_.show_box) return;
    progress_box_open_ = true;

    std::string title, l0, l1;
    bool can_bg = false;
    {
        std::lock_guard lock(job_->mutex);
        title = job_->title;
        l0 = job_->stage_line;
        l1 = job_->detail_line;
        can_bg = job_->kind == Job::Kind::kBuild;
    }

    Box box;
    box.title = title;
    box.lines = {l0.empty() ? "Working..." : l0};
    if (!l1.empty()) box.lines.push_back(l1);
    box.progress = ProgressFraction();

    const std::shared_ptr<Job> job = job_;
    if (can_bg) {
        box.options = {"Run in background", "Cancel"};
        box.cancel = 0;
        box.chosen = [this, job](int choice) {
            progress_box_open_ = false;
            if (choice == 1) {
                job->cancel.store(true);
                if (host_.note) host_.note("Cancelling import...", true);
            }
        };
    } else {
        box.options = {"Cancel"};
        box.cancel = 0;
        box.chosen = [this, job](int) {
            progress_box_open_ = false;
            job->cancel.store(true);
        };
    }
    host_.show_box(std::move(box));
}

void ContentImportFlow::PollJob() {
    if (!job_) return;
    if (!job_->done.load(std::memory_order_acquire)) {
        if (progress_box_open_ && host_.current_box) {
            if (Box* box = host_.current_box()) {
                std::lock_guard lock(job_->mutex);
                box->title = job_->title;
                box->lines.clear();
                if (job_->kind == Job::Kind::kRuntime) {
                    if (job_->dl_total > 0) {
                        box->lines.push_back("Downloading Python: " +
                                             FormatMb(uint64_t(job_->dl_received)) + " / " +
                                             FormatMb(uint64_t(job_->dl_total)));
                    } else {
                        box->lines.push_back(job_->stage_line);
                    }
                    box->progress = job_->dl_total > 0
                                        ? std::clamp(float(job_->dl_received) / float(job_->dl_total), 0.0f, 1.0f)
                                        : 0.0f;
                } else {
                    const auto elapsed = int(std::chrono::duration_cast<std::chrono::seconds>(
                                                 std::chrono::steady_clock::now() - job_->started)
                                                 .count());
                    std::string line0 = job_->stage_line;
                    if (job_->item_done > 0 && job_->item_total > job_->item_done && elapsed > 0) {
                        const int est_left =
                            (elapsed * (job_->item_total - job_->item_done)) / job_->item_done;
                        line0 += " \xC2\xB7 " + FormatDuration(elapsed) + " elapsed, ~" +
                                 FormatDuration(est_left) + " left";
                    } else if (elapsed > 0) {
                        line0 += " \xC2\xB7 " + FormatDuration(elapsed);
                    }
                    box->lines.push_back(line0);
                    if (!job_->detail_line.empty()) box->lines.push_back(job_->detail_line);
                    box->progress = job_->item_total > 0
                                        ? std::clamp(float(job_->item_done) / float(job_->item_total), 0.0f, 1.0f)
                                        : 0.0f;
                }
            }
        }
        return;
    }

    auto done = std::move(job_);
    const bool was_open = progress_box_open_;
    progress_box_open_ = false;
    if (was_open && host_.close_box) host_.close_box();
    FinishJob(std::move(done));
}

void ContentImportFlow::FinishJob(std::shared_ptr<Job> done) {
    if (done->kind == Job::Kind::kRuntime) {
        auto next = std::move(after_runtime_ready_);
        if (done->cancelled) {
            if (host_.note) host_.note("Python runtime download cancelled", false);
            return;
        }
        if (!done->error.empty()) {
            if (host_.show_box) {
                host_.show_box(Box{.title = "Couldn't set up Python",
                                   .lines = {done->error},
                                   .options = {"OK"},
                                   .cancel = 0});
            }
            return;
        }
        if (host_.note) host_.note("Python runtime ready", true);
        if (next) next();
        return;
    }

    if (done->kind == Job::Kind::kIdentify) {
        if (done->cancelled) {
            if (host_.note) host_.note("Scan cancelled", false);
            return;
        }
        if (!done->error.empty()) {
            if (host_.show_box) {
                host_.show_box(Box{.title = "Couldn't read copy",
                                   .lines = {done->error},
                                   .options = {"OK"},
                                   .cancel = 0});
            }
            return;
        }
        if (done->identified.empty()) {
            if (host_.show_box) {
                host_.show_box(Box{
                    .title = "No Rock Band 1 or 2 copy found",
                    .lines = {"Nothing in " + ShortLeaf(rex::path_to_utf8(done->picked_path)) +
                              " was recognized as an Xbox 360 copy of Rock Band 1 or 2."},
                    .options = {"OK"},
                    .cancel = 0,
                });
            }
            return;
        }
        std::string added_names;
        for (const ci::CopyInfo& info : done->identified) {
            ci::Manifest m = ci::ReadGameManifest(folder_, info.game).value_or(ci::Manifest{});
            m.schema_version = ci::kSchemaVersion;
            m.game = info.game;
            m.copy = info;
            if (!m.types.contains("songs")) {
                ci::TypeRecord songs;
                songs.enabled = true;
                m.types["songs"] = std::move(songs);
            }
            const std::string err = ci::WriteManifest(ci::ManifestPath(folder_, info.game), m);
            if (!err.empty()) {
                REXLOG_WARN("Content import: couldn't write manifest for {}: {}", info.game, err);
                continue;
            }
            if (!added_names.empty()) added_names += " and ";
            added_names += info.display_name.empty() ? DisplayNameForGame(info.game) : info.display_name;
        }
        Reload();
        if (host_.note && !added_names.empty()) {
            host_.note("Added " + added_names, true);
        }
        return;
    }

    // Build job finished
    Reload();
    if (done->cancelled) {
        if (host_.note) host_.note("Import cancelled; existing content stays intact", false);
        return;
    }

    // Hot-add any newly imported songs when running in game.
    std::vector<fs::path> hot_files;
    bool any_staged = false;
    std::vector<std::string> summary_lines;
    fs::path last_log;
    for (const auto& o : done->outcomes) {
        if (!o.log_path.empty()) last_log = o.log_path;
        if (o.staged_for_restart) any_staged = true;
        hot_files.insert(hot_files.end(), o.added_song_files.begin(), o.added_song_files.end());

        const std::string name = DisplayNameForGame(o.game);
        if (!o.error.empty()) {
            summary_lines.push_back(name + ": " + o.error);
        } else {
            std::string line = name + ": " + std::to_string(o.built) + " songs imported";
            if (o.skipped > 0) line += ", " + std::to_string(o.skipped) + " skipped";
            if (o.failed > 0) line += ", " + std::to_string(o.failed) + " failed (see log)";
            summary_lines.push_back(line + ".");
        }
    }
    if (!hot_files.empty() && host_.on_songs_added) {
        host_.on_songs_added(std::move(hot_files));
        summary_lines.push_back("New songs were added to Quickplay and are ready without restarting.");
    } else if (any_staged) {
        summary_lines.push_back("Rebuilt songs apply at the next start.");
    }

    if (summary_lines.empty()) return;

    Box box;
    box.title = "Content Import finished";
    box.lines = std::move(summary_lines);
    std::vector<std::function<void()>> actions;
    if (any_staged && host_.restart) {
        box.options.push_back("Restart band3 now");
        actions.push_back([this] { host_.restart(); });
    }
    if (!last_log.empty() && host_.open_log) {
        box.options.push_back("Open log");
        actions.push_back([this, last_log] { host_.open_log(last_log); });
    }
    box.options.push_back("OK");
    actions.push_back([] {});
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [actions = std::move(actions)](int choice) {
        if (choice >= 0 && size_t(choice) < actions.size()) actions[size_t(choice)]();
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::AskRemove(const GameEntry& entry) {
    const std::string game = entry.game;
    const std::string name = DisplayNameForGame(game);
    Box box;
    box.title = "Remove " + name + "?";
    box.lines = {
        "Deletes band3's imported files for " + name + ". Your original Xbox 360 copy is never touched.",
    };
    if (host_.where == Where::kInGame) {
        box.lines.push_back("In game, removal applies at the next start.");
    }
    box.options = {"Remove", "Cancel"};
    box.cancel = 1;
    box.chosen = [this, game](int choice) {
        if (choice == 0) ExecuteRemove(game);
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::ExecuteRemove(const std::string& game) {
    const std::string name = DisplayNameForGame(game);
    if (host_.where == Where::kInGame) {
        const std::string err = ci::StagePendingRemove(folder_, game);
        if (!err.empty()) {
            if (host_.note) host_.note(err, false);
            return;
        }
        Reload();
        Box box;
        box.title = name + " marked for removal";
        box.lines = {"band3 removes its imported files at the next start."};
        box.options = {"Later, at the next start"};
        box.cancel = 0;
        if (host_.restart) box.options.push_back("Restart band3 now");
        box.chosen = [this](int choice) {
            if (choice == 1 && host_.restart) host_.restart();
        };
        if (host_.show_box) host_.show_box(std::move(box));
        return;
    }

    const std::string err = ci::RemoveGameLayer(folder_, game);
    if (!err.empty()) {
        if (host_.note) host_.note(err, false);
        return;
    }
    Reload();
    if (host_.note) host_.note("Removed " + name + " import", true);
}

void ContentImportFlow::ConfirmLeaveWhileRunning(std::function<void()> proceed) {
    if (!IsRunning()) {
        if (proceed) proceed();
        return;
    }
    Box box;
    box.title = "An import is running";
    box.lines = {ProgressSummary() + "."};
    std::vector<std::function<void()>> actions;
    box.options.push_back("Wait (view progress)");
    actions.push_back([this] { ShowProgressBox(); });
    if (host_.where == Where::kInGame) {
        box.options.push_back("Keep running in background");
        actions.push_back(proceed);
    }
    box.options.push_back("Cancel import");
    actions.push_back([this, proceed = std::move(proceed)] {
        if (job_) job_->cancel.store(true);
        if (proceed) proceed();
    });
    box.cancel = 0;
    box.chosen = [actions = std::move(actions)](int choice) {
        if (choice >= 0 && size_t(choice) < actions.size()) actions[size_t(choice)]();
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

}  // namespace band3::launcher::ui
