#include "content_import_flow.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <thread>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "src/Content/content_import_fetch.h"
#include "src/Content/content_import_rb3.h"
#include "src/Content/game_version.h"
#include "src/Content/save_import.h"
#include "src/Launcher/game_search.h"

namespace band3::launcher::ui {

namespace ci = band3::content_import;
namespace fs = std::filesystem;

namespace {

struct UiTypeMeta {
    ci::TypeSpec spec;
    std::string label;
    std::string description;
};

std::string DisplayNameForGame(std::string_view game) {
    if (game == "rb1") return "Rock Band";
    if (game == "rb2") return "Rock Band 2";
    if (game == "gh2") return "Guitar Hero II";
    if (game == "gh3") return "Guitar Hero III";
    if (game == "gha") return "Guitar Hero: Aerosmith";
    if (game == "ghwt") return "Guitar Hero World Tour";
    if (game == "ghm") return "Guitar Hero: Metallica";
    if (game == "ghvh") return "Guitar Hero: Van Halen";
    if (game == "gh5") return "Guitar Hero 5";
    if (game == "ghwor") return "Guitar Hero: Warriors of Rock";
    if (game == "bh") return "Band Hero";
    return std::string(game);
}

std::string FormatLabel(std::string_view fmt) {
    if (fmt == "god") return "Games on Demand";
    if (fmt == "iso") return "ISO";
    if (fmt == "extracted_disc") return "Extracted disc";
    if (fmt == "extracted_ark") return "Extracted";
    return {};
}

std::vector<UiTypeMeta> MetaForGame(std::string_view game) {
    if (game == "rb1") {
        return {
            {ci::TypeSpec{"songs", 1, {}, false, false, 2400ull << 20, 120},
             "Songs",
             "Imports Rock Band 1's disc songs into band3's library as individual packages. "
             "Songs you already have in your song folders (such as an official export pack) "
             "are skipped automatically."},
            {ci::TypeSpec{"venues", 1, {}, true, true, 650ull << 20, 45},
             "Venues",
             "41 Rock Band 1 venues (small clubs, big clubs, arenas, and 9 theaters) with their "
             "crowd reactions, theater crowd loops, and band-name sign fonts."},
            {ci::TypeSpec{"sounds", 1, {}, true, true, 5ull << 20, 5},
             "In-game sounds",
             "Classic misses, overdrive, fail-outs, and count-in sounds (Settings > Audio > "
             "In-game sounds: Classic). When Rock Band 2 is also added, Rock Band 2 supplies them."},
            {ci::TypeSpec{"movies", 1, {}, false, false, 220ull << 20, 5},
             "Intro and credits movies",
             "Rock Band 1's intro cinematic and end credits movies (Settings > Game > Movies)."},
        };
    }
    if (game == "rb2") {
        return {
            {ci::TypeSpec{"songs", 1, {}, false, false, 3500ull << 20, 180},
             "Songs",
             "Imports Rock Band 2's disc songs into band3's library as individual packages. "
             "Songs you already have in your song folders (such as an official export pack) "
             "are skipped automatically."},
            {ci::TypeSpec{"venues", 1, {}, true, false, 950ull << 20, 60},
             "Venues",
             "56 Rock Band 2 venues (small clubs, big clubs, arenas, and 11 theaters) with their "
             "crowd reactions, theater crowd loops, and band-name sign fonts."},
            {ci::TypeSpec{"characters", 1, {"clothes"}, true, false, 5ull << 20, 5},
             "Characters",
             "99 classic Rock Band 1 and 2 stock characters selectable in Rock Band 3. Requires "
             "Clothes to be enabled so they wear their original outfits."},
            {ci::TypeSpec{"clothes", 1, {}, true, false, 180ull << 20, 90},
             "Clothes",
             "241 classic Rock Band 2 tops, hair, hats, bandanas, and gloves added to the "
             "character creator's shops."},
            {ci::TypeSpec{"sounds", 1, {}, true, false, 5ull << 20, 5},
             "In-game sounds",
             "Classic misses, overdrive, fail-outs, and count-in sounds (Settings > Audio > "
             "In-game sounds: Classic)."},
            {ci::TypeSpec{"movies", 1, {}, false, false, 220ull << 20, 5},
             "Intro and credits movies",
             "Rock Band 2's intro cinematic and end credits movies (Settings > Game > Movies)."},
        };
    }
    if (game == "gh2") {
        return {
            {ci::TypeSpec{"characters", 1, {}, true, false, 65ull << 20, 180},
             "Characters",
             "19 Guitar Hero II characters with portraits, hair/cloth physics, and baked lighting "
             "(selectable in the Characters list)."},
        };
    }
    if (game == "gh3") {
        return {
            {ci::TypeSpec{"characters", 1, {}, true, false, 130ull << 20, 240},
             "Characters",
             "23 Guitar Hero III characters with portraits, hair/wing physics, and baked lighting "
             "(selectable in the Characters list)."},
        };
    }
    if (game == "gha") {
        return {
            {ci::TypeSpec{"characters", 1, {}, true, false, 40ull << 20, 90},
             "Characters",
             "6 Guitar Hero: Aerosmith characters (Aerosmith and DMC) with portraits and baked "
             "lighting (selectable in the Characters list)."},
        };
    }
    if (game == "ghwt") {
        return {
            {ci::TypeSpec{"characters", 1, {}, true, false, 150ull << 20, 240},
             "Characters",
             "28 Guitar Hero World Tour characters (10 guest rockers and 18 story characters) with "
             "portraits, hair/cloth physics, and baked lighting (selectable in the Characters list)."},
        };
    }
    if (game == "ghm") {
        return {
            {ci::TypeSpec{"characters", 2, {}, true, false, 95ull << 20, 160},
             "Characters",
             "16 Guitar Hero: Metallica characters (Metallica modern, Classic, and Zombie, Lemmy, "
             "King Diamond, and Zach Harmon) with portraits, hair physics, and baked lighting "
             "(selectable in the Characters list)."},
        };
    }
    if (game == "ghvh") {
        return {
            {ci::TypeSpec{"characters", 2, {}, true, false, 40ull << 20, 90},
             "Characters",
             "8 Guitar Hero: Van Halen characters (Eddie, Alex, David Lee Roth, and Wolfgang Van "
             "Halen in modern and vintage outfits) with portraits, hair physics, and baked lighting "
             "(selectable in the Characters list)."},
        };
    }
    if (game == "gh5") {
        return {
            {ci::TypeSpec{"characters", 2, {}, true, false, 90ull << 20, 150},
             "Characters",
             "15 Guitar Hero 5 characters (guest stars and story rockers) with portraits, hair "
             "physics, and baked lighting (selectable in the Characters list)."},
        };
    }
    if (game == "ghwor") {
        return {
            {ci::TypeSpec{"characters", 1, {}, true, false, 130ull << 20, 200},
             "Characters",
             "22 Guitar Hero: Warriors of Rock characters (warriors, street outfits, Demigod, "
             "Minotaur, and Arthas) with portraits and baked lighting (selectable in the "
             "Characters list)."},
        };
    }
    if (game == "bh") {
        return {
            {ci::TypeSpec{"characters", 2, {}, true, false, 100ull << 20, 160},
             "Characters",
             "17 Band Hero characters (Taylor Swift, Adam Levine, No Doubt, Electrika Steel, "
             "Quinton, Midori, and story outfits) with portraits, hair physics, and baked lighting "
             "(selectable in the Characters list)."},
        };
    }
    return {};
}

std::vector<ci::TypeSpec> SpecsForGame(std::string_view game) {
    std::vector<ci::TypeSpec> out;
    for (auto& m : MetaForGame(game)) out.push_back(std::move(m.spec));
    return out;
}

std::string TypeLabel(std::string_view game, std::string_view type_id) {
    for (const auto& m : MetaForGame(game)) {
        if (m.spec.id == type_id) return m.label;
    }
    return std::string(type_id);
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
    const fs::path p = rex::string::to_path(path);
    const fs::path leaf = p.filename().empty() ? p.parent_path().filename() : p.filename();
    const std::string name = rex::string::PathToUTF8(leaf.empty() ? p : leaf);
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
        const std::string name = rex::string::PathToUTF8(e.path().filename());
        if (name.starts_with(prefix) && name.ends_with(".log")) {
            if (best.empty() || e.path().filename() > best.filename()) best = e.path();
        }
    }
    return best;
}

std::string JoinCsv(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out.push_back(',');
        out += items[i];
    }
    return out;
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
    std::string active_type;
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
        int built_total = 0;
        int skipped_total = 0;
        int failed_total = 0;
        std::vector<std::string> type_summaries;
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
    const fs::path game_data = host_.game_data_root ? host_.game_data_root() : fs::path();
    const uint64_t versions = content::VersionRevision();
    if (!loaded_ || folder != folder_ || game_data != game_data_folder_ || versions != versions_) {
        folder_ = folder;
        game_data_folder_ = game_data;
        versions_ = versions;
        rb3_fingerprint_ = ci::Rb3Fingerprint(*content::OpenGame(game_data_folder_).files);
        Reload();
    }
    PollJob();
    RefreshCloneHero(false);
}

void ContentImportFlow::Reload() {
    loaded_ = true;
    entries_.clear();
    shadowed_.clear();
    pending_ = folder_.empty() ? ci::PendingState{} : ci::ReadPending(folder_);
    if (folder_.empty()) return;

    // Read RB2 fingerprint first so RB1 staleness reflects whether RB2 was added/changed.
    std::string current_rb2_fp;
    if (const auto rb2_m = ci::ReadGameManifest(folder_, "rb2")) {
        current_rb2_fp = rb2_m->copy.fingerprint;
    }

    std::error_code ec;
    for (std::string_view game : ci::GameLayerOrder()) {
        const auto m = ci::ReadGameManifest(folder_, game);
        if (!m) continue;
        GameEntry entry;
        entry.game = std::string(game);
        entry.manifest = *m;
        entry.copy_exists = !m->copy.path.empty() && fs::exists(rex::string::to_path(m->copy.path), ec);
        std::optional<ci::PendingOpKind> pend;
        for (const auto& op : pending_.ops) {
            if (op.game == game) pend = op.kind;
        }
        auto specs = SpecsForGame(game);
        // When RB2 is present, RB1 doesn't need to build sounds (RB2 supplies them).
        if (game == "rb1" && !current_rb2_fp.empty()) {
            std::erase_if(specs, [](const ci::TypeSpec& s) { return s.id == "sounds"; });
        }
        entry.status = ci::EvaluateStatus(
            entry.manifest, specs, rb3_fingerprint_, game == "rb1" ? current_rb2_fp : "",
            entry.copy_exists, pend);
        entry.last_log = FindLatestLog(folder_, game);
        entries_.push_back(std::move(entry));
    }

    const fs::path legacy = host_.legacy_imports_folder ? host_.legacy_imports_folder() : fs::path();
    shadowed_ = ci::FindShadowedFiles(folder_, legacy);
    RefreshCloneHero(true);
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

bool ContentImportFlow::HasSongs(std::string_view game) const {
    for (const auto& e : entries_) {
        if (e.game != game) continue;
        const auto it = e.manifest.types.find("songs");
        return it != e.manifest.types.end() && it->second.enabled && it->second.recipe_version > 0;
    }
    return false;
}

bool ContentImportFlow::Rb2ProvidesSounds() const {
    for (const auto& e : entries_) {
        if (e.game != "rb2") continue;
        const auto it = e.manifest.types.find("sounds");
        return it == e.manifest.types.end() || it->second.enabled;
    }
    return false;
}

std::string ContentImportFlow::CurrentRb2Fingerprint() const {
    for (const auto& e : entries_) {
        if (e.game == "rb2") return e.manifest.copy.fingerprint;
    }
    return {};
}

std::vector<std::string> ContentImportFlow::TypesToBuildFor(const GameEntry& entry,
                                                            bool force_rebuild_all) const {
    std::vector<std::string> out;
    const auto specs = SpecsForGame(entry.game);
    const std::string cur_rb2_fp = entry.game == "rb1" ? CurrentRb2Fingerprint() : "";
    const bool skip_rb1_sounds = entry.game == "rb1" && Rb2ProvidesSounds();
    for (const auto& spec : specs) {
        if (skip_rb1_sounds && spec.id == "sounds") continue;
        if (host_.songs_only && spec.id != "songs") continue;
        const auto it = entry.manifest.types.find(spec.id);
        const bool enabled = (it != entry.manifest.types.end()) ? it->second.enabled : false;
        if (!enabled) continue;
        if (force_rebuild_all) {
            out.push_back(spec.id);
        } else if (it == entry.manifest.types.end() ||
                   ci::IsTypeStale(it->second, spec, entry.manifest.rb3_fingerprint, rb3_fingerprint_,
                                   entry.manifest.rb2_fingerprint, cur_rb2_fp)) {
            out.push_back(spec.id);
        }
    }
    return out;
}

std::vector<std::string> ContentImportFlow::PendingGames() const {
    std::vector<std::string> out;
    for (const auto& e : entries_) {
        if (!e.copy_exists) continue;
        if (TypesToBuildFor(e, false).empty()) continue;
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
        const std::string label =
            job_->active_type.empty() ? "Importing" : TypeLabel(job_->active_game, job_->active_type);
        return label + " " + std::to_string(job_->item_done) + "/" + std::to_string(job_->item_total);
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
    options.import_shadowed_count = int(shadowed_.size());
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
        const std::string fmt = FormatLabel(e.manifest.copy.format);
        grp.header = fmt.empty() ? name : (name + " \xC2\xB7 " + fmt);

        if (running && active_game == e.game) {
            grp.status = ProgressSummary();
            grp.action_label = "Import running";
        } else {
            switch (e.status.kind) {
            case ci::GameStatusKind::kNotImported:
                grp.status = "Not imported yet.";
                grp.action_label = "Import now";
                break;
            case ci::GameStatusKind::kUpToDate: {
                std::string latest_date;
                std::vector<std::string> parts;
                for (const auto& m : MetaForGame(e.game)) {
                    const auto it = e.manifest.types.find(m.spec.id);
                    if (it == e.manifest.types.end() || !it->second.enabled ||
                        it->second.recipe_version == 0) {
                        continue;
                    }
                    if (!it->second.built_time.empty() && it->second.built_time > latest_date) {
                        latest_date = it->second.built_time;
                    }
                    if (m.spec.id == "songs") {
                        parts.push_back(std::to_string(it->second.items_built.size()) + " songs");
                    } else if (m.spec.id == "venues") {
                        parts.push_back(std::to_string(it->second.items_built.size()) + " venues");
                    } else if (m.spec.id == "clothes") {
                        parts.push_back(std::to_string(it->second.items_built.size()) + " clothes");
                    } else if (m.spec.id == "characters") {
                        parts.push_back(std::to_string(it->second.items_built.size()) + " characters");
                    } else if (m.spec.id == "sounds") {
                        parts.push_back("sounds");
                    } else if (m.spec.id == "movies") {
                        parts.push_back("movies");
                    }
                }
                std::string detail = "Imported";
                if (!latest_date.empty()) detail += " " + StampDate(latest_date);
                if (!parts.empty()) {
                    detail += " \xC2\xB7 ";
                    for (size_t i = 0; i < parts.size(); ++i) {
                        if (i) detail += ", ";
                        detail += parts[i];
                    }
                }
                grp.status = detail + " \xC2\xB7 up to date.";
                grp.action_label = "Manage";
                break;
            }
            case ci::GameStatusKind::kNewerBuildAvailable: {
                std::string stale_list;
                for (size_t i = 0; i < e.status.stale_types.size(); ++i) {
                    if (i) stale_list += ", ";
                    stale_list += TypeLabel(e.game, e.status.stale_types[i]);
                }
                grp.status = "Updates available (" +
                             (stale_list.empty() ? "content" : stale_list) +
                             "). Open Manage to rebuild.";
                grp.action_label = "Manage";
                break;
            }
            case ci::GameStatusKind::kCopyNotFound:
                grp.status = "Not found at " + e.manifest.copy.path + ": pick it again.";
                grp.action_label = "Manage";
                break;
            case ci::GameStatusKind::kLastImportFailed:
                grp.status = "Last import failed: " + e.status.detail;
                grp.action_label = "Manage";
                break;
            case ci::GameStatusKind::kPendingApply:
                grp.status = e.status.detail + ".";
                grp.action_label = "Manage";
                break;
            }
        }
        for (const auto& m : MetaForGame(e.game)) {
            grp.type_labels.push_back(m.label);
        }
        options.import_groups.push_back(std::move(grp));
    }
    options.import_all = !running && PendingGames().size() >= 2;
    options.clonehero_status =
        folder_.empty() ? std::nullopt : std::optional<std::string>(CloneHeroStatusLine());
}

std::string ContentImportFlow::AddCopyValue() const {
    if (IsRunning() && job_->kind == Job::Kind::kIdentify) return "Scanning...";
    return "Pick";
}

std::string ContentImportFlow::ImportAllValue() const {
    const size_t n = PendingGames().size();
    return n == 1 ? "1 game" : std::to_string(n) + " games";
}

std::string ContentImportFlow::ShadowedValue() const {
    return shadowed_.size() == 1 ? "1 file" : std::to_string(shadowed_.size()) + " files";
}

std::string ContentImportFlow::TypeValue(int encoded_index) const {
    const GameEntry* e = EntryAt(encoded_index >> 8);
    if (!e) return "Off";
    const int type_idx = encoded_index & 0xFF;
    const auto metas = MetaForGame(e->game);
    if (type_idx < 0 || size_t(type_idx) >= metas.size()) return "Off";
    const std::string& type_id = metas[size_t(type_idx)].spec.id;
    if (e->game == "rb1" && type_id == "sounds" && Rb2ProvidesSounds()) {
        return "From RB2";
    }
    const auto it = e->manifest.types.find(type_id);
    return (it != e->manifest.types.end() && it->second.enabled) ? "On" : "Off";
}

std::string ContentImportFlow::ActionValue(int game_index) const {
    const GameEntry* e = EntryAt(game_index);
    if (!e) return "";
    if (IsRunning()) {
        std::lock_guard lock(job_->mutex);
        if (job_->active_game == e->game) return "Progress";
    }
    if (e->status.kind == ci::GameStatusKind::kNotImported) return "Start";
    return "Options";
}

std::string ContentImportFlow::AddCopyAbout() const {
    return "Pick a Games on Demand folder, an Xbox 360 .iso disc image, or an extracted copy of "
           "Rock Band 1 or 2, Guitar Hero II through Warriors of Rock, or Band Hero. Folders "
           "containing multiple copies add all of them at once. Drives are never searched "
           "automatically.";
}

std::string ContentImportFlow::ImportAllAbout() const {
    return "Imports all added copies that have pending or updated content enabled.";
}

std::string ContentImportFlow::ShadowedAbout() const {
    return "Older hand-copied files in your game folder or assets\\imports override files from "
           "Content Import. Moving only those conflicting files to a backup lets band3 use your "
           "imports while leaving settings and other mods intact.";
}

std::string ContentImportFlow::TypeAbout(int encoded_index) const {
    const GameEntry* e = EntryAt(encoded_index >> 8);
    if (!e) return "";
    const int type_idx = encoded_index & 0xFF;
    const auto metas = MetaForGame(e->game);
    if (type_idx < 0 || size_t(type_idx) >= metas.size()) return "";
    return metas[size_t(type_idx)].description;
}

std::string ContentImportFlow::ActionAbout(int game_index) const {
    const GameEntry* e = EntryAt(game_index);
    if (!e) return "";
    std::string about = "Source: " + e->manifest.copy.path;
    if (!e->manifest.copy.title_id.empty()) about += " (Title ID " + e->manifest.copy.title_id + ")";
    about += ".";
    if (host_.where == Where::kInGame) {
        about += "\n\nIn game, newly imported disc songs appear in Quickplay right away without "
                 "restarting. Venues, movies, sounds, clothes, characters, and rebuilds apply at "
                 "the next start.";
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
    box.lines = {"Pick an .iso, a Games on Demand folder, or an extracted folder.",
                 "Folders containing multiple copies add all of them at once."};
    box.options = {"Browse drives and folders", "Choose a folder...",
                   "Choose an .iso...", "Cancel"};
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

void ContentImportFlow::ResolveShadowed() {
    Refresh();
    if (shadowed_.empty()) return;

    const size_t n = shadowed_.size();
    Box box;
    box.title = "Move conflicting files to backup?";
    box.lines = {
        n == 1 ? "1 file in your game folder or assets\\imports overrides a file provided by "
                 "Content Import."
               : std::to_string(n) +
                     " files in your game folder or assets\\imports override files provided by "
                     "Content Import.",
        "band3 will move only those files into imports\\shadowed_backup_<date>\\. Your settings "
        "and other mods stay untouched.",
    };
    box.options = {"Move to backup", "Cancel"};
    box.cancel = 1;
    box.chosen = [this](int choice) {
        if (choice != 0) return;
        fs::path backup_dir;
        const std::string err =
            ci::BackupShadowedFiles(folder_, shadowed_, save_import::NowStamp(), &backup_dir);
        if (!err.empty()) {
            if (host_.note) host_.note(err, false);
            return;
        }
        Reload();
        if (host_.where == Where::kInGame && host_.restart && host_.show_box) {
            Box done;
            done.title = "Conflicting files backed up";
            done.lines = {"Moved to " + rex::string::PathToUTF8(backup_dir) + ".",
                          "Restart band3 to load the imported files."};
            done.options = {"Restart band3 now", "Later"};
            done.cancel = 1;
            done.chosen = [this](int c) {
                if (c == 0 && host_.restart) host_.restart();
            };
            host_.show_box(std::move(done));
        } else if (host_.note) {
            host_.note("Moved conflicting files to " + ShortLeaf(rex::string::PathToUTF8(backup_dir)), true);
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
        box.lines = {"Browse to your Rock Band or Guitar Hero copy (GoD folder, .iso, or extracted disc)."};
        for (const fs::path& root : SearchRoots()) {
            box.options.push_back(DescribeRoot(root));
            box.details.push_back(rex::string::PathToUTF8(root));
            items->push_back({Entry::kDir, root});
        }
        box.options.push_back("Cancel");
        box.details.push_back("");
        items->push_back({Entry::kCancel, {}});
        box.cancel = int(box.options.size()) - 1;
    } else {
        box.title = rex::string::PathToUTF8(folder->filename().empty() ? *folder : folder->filename());
        box.lines = {rex::string::PathToUTF8(*folder)};

        box.options.push_back("Use this folder");
        box.details.push_back("Scan this folder for supported Xbox 360 copies");
        items->push_back({Entry::kUseHere, *folder});

        const fs::path parent = folder->parent_path();
        box.options.push_back("Up one folder");
        box.details.push_back(parent == *folder ? "Back to drives" : rex::string::PathToUTF8(parent));
        items->push_back({Entry::kUp, parent == *folder ? fs::path() : parent});

        constexpr size_t kMaxShown = 14;
        size_t shown = 0;
        for (const fs::path& iso : ListFiles(*folder, ".iso")) {
            if (shown++ >= kMaxShown) break;
            box.options.push_back(rex::string::PathToUTF8(iso.filename()));
            box.details.push_back("Disc image (.iso)");
            items->push_back({Entry::kIso, iso});
        }
        for (const fs::path& sub : ListFolders(*folder)) {
            if (shown++ >= kMaxShown) break;
            box.options.push_back(rex::string::PathToUTF8(sub.filename()) + "/");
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

void ContentImportFlow::CommitToggle(const std::string& game, const std::string& type_id,
                                     bool turn_on, bool cascade_off) {
    GameEntry* target = nullptr;
    for (auto& e : entries_) {
        if (e.game == game) {
            target = &e;
            break;
        }
    }
    if (!target) return;

    std::set<std::string> cur;
    for (const auto& [k, rec] : target->manifest.types) {
        if (rec.enabled) cur.insert(k);
    }
    const auto specs = SpecsForGame(game);
    const ci::ToggleOutcome out = ci::ApplyToggle(cur, specs, type_id, turn_on, cascade_off);
    if (!turn_on && !cascade_off && !out.blocking_dependents.empty() && host_.show_box) {
        std::string deps;
        for (size_t i = 0; i < out.blocking_dependents.size(); ++i) {
            if (i) deps += " and ";
            deps += TypeLabel(game, out.blocking_dependents[i]);
        }
        const std::string target_label = TypeLabel(game, type_id);
        Box box;
        box.title = "Turn off " + target_label + " and " + deps + "?";
        if (type_id == "clothes" && out.blocking_dependents.size() == 1 &&
            out.blocking_dependents[0] == "characters") {
            box.lines = {"The classic characters wear these clothes, so turning off Clothes "
                         "turns off Characters too."};
        } else {
            box.lines = {deps + " need " + target_label + ", so turning off " + target_label +
                         " turns off " + deps + " too."};
        }
        box.options = {"Turn off " + target_label + " and " + deps, "Cancel"};
        box.cancel = 1;
        box.chosen = [this, game, type_id](int c) {
            if (c == 0) CommitToggle(game, type_id, false, true);
        };
        host_.show_box(std::move(box));
        return;
    }

    for (const auto& spec : specs) {
        target->manifest.types[spec.id].enabled = out.enabled.contains(spec.id);
    }
    const std::string err = ci::WriteManifest(ci::ManifestPath(folder_, game), target->manifest);
    if (!err.empty()) {
        if (host_.note) host_.note(err, false);
    } else if (!out.auto_enabled.empty() && host_.note) {
        host_.note("Turned on " + TypeLabel(game, out.auto_enabled[0]) + " too (needed for " +
                       TypeLabel(game, type_id) + ")",
                   true);
    }
    Reload();
}

void ContentImportFlow::ToggleType(int encoded_index) {
    Refresh();
    if (IsRunning()) return;
    GameEntry* e = EntryAt(encoded_index >> 8);
    if (!e) return;
    const int type_idx = encoded_index & 0xFF;
    const auto metas = MetaForGame(e->game);
    if (type_idx < 0 || size_t(type_idx) >= metas.size()) return;
    const std::string type_id = metas[size_t(type_idx)].spec.id;
    if (e->game == "rb1" && type_id == "sounds" && Rb2ProvidesSounds()) {
        if (host_.note) {
            host_.note("Classic in-game sounds are supplied by your Rock Band 2 copy", true);
        }
        return;
    }
    const auto it = e->manifest.types.find(type_id);
    const bool currently_on = (it != e->manifest.types.end() && it->second.enabled);
    CommitToggle(e->game, type_id, !currently_on, false);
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
        ConfirmAndStartBuild({e->game}, false);
        return;
    }

    const std::string game = e->game;
    const std::string name = DisplayNameForGame(game);
    const fs::path last_log = e->last_log;
    const bool copy_exists = e->copy_exists;
    const bool pending = e->status.kind == ci::GameStatusKind::kPendingApply;
    const bool has_updates = !TypesToBuildFor(*e, false).empty();

    Box box;
    box.title = name;
    box.lines = {e->manifest.copy.path};

    std::vector<std::function<void()>> actions;
    if (pending && host_.restart) {
        box.options.push_back("Restart band3 now");
        actions.push_back([this] { host_.restart(); });
    }
    if (copy_exists) {
        if (has_updates) {
            box.options.push_back("Import pending / updated types");
            actions.push_back([this, game] { ConfirmAndStartBuild({game}, false); });
        }
        box.options.push_back("Rebuild all enabled types");
        actions.push_back([this, game] { ConfirmAndStartBuild({game}, true); });
    } else {
        box.options.push_back("Pick copy again...");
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
    ConfirmAndStartBuild(games, false);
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
    box.title = "Importing needs Python";
    box.lines = {
        "band3 will download Python " + artifact->python_version +
            (artifact->wheels.empty() ? "" : " and the packages it uses (NumPy, Pillow, Embree)") + ": " +
            FormatMb(artifact->TotalDownloadBytes()) + " from " + artifact->source + ".",
        "You only do this once. It goes in your user data folder.",
    };
    box.options = {"Download", "Cancel"};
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
    job->dl_total = int64_t(artifact->TotalDownloadBytes());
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
    const auto scripts = ci::FindScriptsParent(rex::platform::GetExecutableFolder());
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
    job->stage_line = "Inspecting " + ShortLeaf(rex::string::PathToUTF8(path)) + "...";
    job->picked_path = path;
    job_ = job;
    ShowProgressBox();

    const fs::path py = *python_exe;
    const fs::path sc = *scripts;
    std::thread([job, py, sc, path] {
        ci::RunnerCall call;
        call.python_exe = py;
        call.scripts_parent = sc;
        call.args = {"identify", rex::string::PathToUTF8(path)};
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

void ContentImportFlow::ConfirmAndStartBuild(const std::vector<std::string>& games,
                                             bool force_rebuild_all) {
    std::vector<std::string> enabled_games;
    uint64_t required = 0;
    bool needs_rb3 = false;
    std::vector<std::string> untested;

    for (const std::string& g : games) {
        for (const auto& e : entries_) {
            if (e.game != g) continue;
            const auto types = TypesToBuildFor(e, force_rebuild_all);
            if (types.empty()) continue;
            enabled_games.push_back(g);
            const auto specs = SpecsForGame(g);
            for (const std::string& tid : types) {
                for (const auto& s : specs) {
                    if (s.id == tid) {
                        required += s.estimated_bytes;
                        if (s.uses_rb3) needs_rb3 = true;
                    }
                }
            }
            if (!e.manifest.copy.tested) untested.push_back(DisplayNameForGame(g));
        }
    }
    if (enabled_games.empty()) {
        if (host_.note) host_.note("Turn on at least one content type before importing", false);
        return;
    }

    if (needs_rb3 && rb3_fingerprint_.empty()) {
        if (host_.show_box) {
            host_.show_box(Box{
                .title = "Rock Band 3 needed",
                .lines = {"Venues, sounds, clothes, and characters are built to match your copy of "
                          "Rock Band 3. Pick it first in the launcher (Set Up Rock Band 3 or "
                          "Settings > Game > Game copy)."},
                .options = {"OK"},
                .cancel = 0,
            });
        }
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

    auto launch = [this, enabled_games, force_rebuild_all] {
        EnsureRuntimeThen([this, enabled_games, force_rebuild_all] {
            StartBuild(enabled_games, force_rebuild_all);
        });
    };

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

void ContentImportFlow::StartBuild(const std::vector<std::string>& games, bool force_rebuild_all) {
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    const auto python_exe = artifact ? ci::FindInstalledPython(folder_, *artifact) : std::nullopt;
    const auto scripts = ci::FindScriptsParent(rex::platform::GetExecutableFolder());
    if (!artifact || !python_exe || !scripts) {
        if (host_.note) host_.note("Importer runtime or scripts are missing", false);
        return;
    }

    // Snapshot manifests + peer copy paths on UI thread before spawning worker.
    struct Target {
        std::string game;
        ci::Manifest manifest;
        std::vector<std::string> build_types;
        std::set<std::string> preserved_types;
        std::string peer_copy_path;
        bool had_existing_songs = false;
        bool had_existing_game = false;
    };
    std::vector<Target> targets;
    std::error_code ec;

    auto find_peer_path = [&](std::string_view other_game) -> std::string {
        for (const auto& e : entries_) {
            if (e.game == other_game && e.copy_exists) return e.manifest.copy.path;
        }
        return {};
    };

    for (const std::string& g : games) {
        for (const auto& e : entries_) {
            if (e.game != g) continue;
            const auto build_types = TypesToBuildFor(e, force_rebuild_all);
            if (build_types.empty()) continue;
            const std::set<std::string> build_set(build_types.begin(), build_types.end());
            std::set<std::string> preserved;
            for (const auto& [tid, rec] : e.manifest.types) {
                if (rec.enabled && rec.recipe_version > 0 && !build_set.contains(tid)) {
                    preserved.insert(tid);
                }
            }
            const fs::path cur_root = ci::GameFolder(folder_, g);
            Target t;
            t.game = g;
            t.manifest = e.manifest;
            t.build_types = build_types;
            t.preserved_types = std::move(preserved);
            t.peer_copy_path =
                (g == "rb1") ? find_peer_path("rb2") : (g == "rb2" ? find_peer_path("rb1") : std::string());
            t.had_existing_songs = fs::is_directory(cur_root / "songs", ec);
            t.had_existing_game = fs::is_directory(cur_root / "game", ec);
            targets.push_back(std::move(t));
            break;
        }
    }
    if (targets.empty()) return;

    const std::vector<fs::path> content_folders =
        host_.content_folders ? host_.content_folders() : std::vector<fs::path>{};
    const bool in_game = host_.where == Where::kInGame;
    const fs::path user_data = folder_;
    const std::vector<std::string> rb3_args = ci::Rb3Args(content::OpenGame(game_data_folder_));
    const fs::path py = *python_exe;
    const fs::path sc = *scripts;
    const std::string lock_hash = artifact->lock_hash;

    auto job = std::make_shared<Job>();
    job->kind = Job::Kind::kBuild;
    job->title = targets.size() == 1 ? ("Importing " + DisplayNameForGame(targets[0].game))
                                     : "Importing game content";
    job->active_game = targets[0].game;
    job->stage_line = "Preparing import...";
    job_ = job;
    ShowProgressBox();

    std::thread([job, targets = std::move(targets), content_folders, in_game, user_data, rb3_args,
                 py, sc, lock_hash] {
        // Scan player's existing content_folders once if any target builds songs.
        bool any_songs = false;
        for (const auto& t : targets) {
            if (std::ranges::find(t.build_types, "songs") != t.build_types.end()) any_songs = true;
        }
        const fs::path skip_file = ci::ImportsRoot(user_data) / "skip_songs.tmp.json";
        std::error_code ec;
        if (any_songs) {
            {
                std::lock_guard lock(job->mutex);
                job->stage_line = "Checking existing song library...";
            }
            const ci::ExistingSongs existing =
                ci::CollectExistingSongs(content_folders, ci::ImportsRoot(user_data));
            fs::create_directories(skip_file.parent_path(), ec);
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
            const fs::path current_dir = ci::GameFolder(user_data, target.game);
            fs::remove_all(staged, ec);
            fs::create_directories(staged, ec);

            {
                std::lock_guard lock(job->mutex);
                job->active_game = target.game;
                job->active_type.clear();
                job->title = "Importing " + DisplayNameForGame(target.game);
                job->stage_line = "Starting " + DisplayNameForGame(target.game) + "...";
                job->detail_line.clear();
                job->item_done = 0;
                job->item_total = 0;
            }

            Job::GameBuildOutcome outcome;
            outcome.game = target.game;
            outcome.log_path = log_path;

            // Preserve untouched enabled types into staged folder before running partial build.
            if (!target.preserved_types.empty()) {
                const std::string copy_err = ci::CopyUntouchedFiles(
                    current_dir, staged, target.manifest, target.preserved_types);
                if (!copy_err.empty()) {
                    fs::remove_all(staged, ec);
                    outcome.error = "Could not preserve unchanged content: " + copy_err;
                    job->outcomes.push_back(std::move(outcome));
                    continue;
                }
            }

            ci::RunnerCall call;
            call.python_exe = py;
            call.scripts_parent = sc;
            call.args = {
                "build",
                "--copy", target.manifest.copy.path,
                "--game", target.game,
                "--types", JoinCsv(target.build_types),
                "--out", rex::string::PathToUTF8(staged),
                "--jobs", std::to_string(jobs_arg),
            };
            call.args.insert(call.args.end(), rb3_args.begin(), rb3_args.end());
            if (!target.peer_copy_path.empty()) {
                call.args.push_back("--peer-copy");
                call.args.push_back(target.peer_copy_path);
            }
            if (std::ranges::find(target.build_types, "songs") != target.build_types.end()) {
                call.args.push_back("--skip-songs");
                call.args.push_back(rex::string::PathToUTF8(skip_file));
            }
            const fs::path existing_clothes =
                current_dir / "game" / "char" / "main" / "classic" / "clothes.txt";
            if (std::ranges::find(target.build_types, "characters") != target.build_types.end() &&
                std::ranges::find(target.build_types, "clothes") == target.build_types.end() &&
                fs::is_regular_file(existing_clothes, ec)) {
                call.args.push_back("--existing-clothes");
                call.args.push_back(rex::string::PathToUTF8(existing_clothes));
            }

            call.log_path = log_path;
            call.below_normal_priority = in_game;
            call.cancel = &job->cancel;
            const std::string active_game = target.game;
            call.on_event = [job, active_game](const ci::RunnerEvent& ev) {
                std::lock_guard lock(job->mutex);
                if (ev.stage == "type_start") {
                    job->active_type = ev.type;
                    job->item_done = 0;
                    job->item_total = 0;
                    job->stage_line = "Importing " + TypeLabel(active_game, ev.type) + "...";
                    job->detail_line.clear();
                } else if (ev.stage == "progress") {
                    job->active_type = ev.type;
                    job->item_done = ev.done;
                    job->item_total = ev.total;
                    job->stage_line = TypeLabel(active_game, ev.type) + " " +
                                      std::to_string(ev.done) + "/" + std::to_string(ev.total);
                    job->detail_line = ev.item;
                    if (!ev.skipped_reason.empty()) job->detail_line += " (skipped)";
                    if (!ev.error.empty()) job->detail_line += " (failed)";
                }
            };

            const ci::RunnerResult res = ci::RunImportCommand(call);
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
            if (!res.done_event->rb3_fingerprint.empty()) {
                next.rb3_fingerprint = res.done_event->rb3_fingerprint;
            }
            if (target.game == "rb1") {
                next.rb2_fingerprint = res.done_event->rb2_fingerprint;
            }
            next.runtime_lock_hash = lock_hash;
            next.last_error.clear();
            next.last_error_time.clear();

            bool built_any_game_asset = false;
            for (const auto& [tid, summary] : res.done_event->type_summaries) {
                ci::TypeRecord rec;
                rec.enabled = true;
                rec.recipe_version = summary.recipe_version;
                rec.built_time = stamp;
                rec.items_built = summary.built;
                rec.items_skipped = summary.skipped;
                rec.items_failed = summary.failed;
                rec.files = summary.files;
                outcome.built_total += int(rec.items_built.size());
                outcome.skipped_total += int(rec.items_skipped.size());
                outcome.failed_total += int(rec.items_failed.size());
                std::string part = std::to_string(rec.items_built.size()) + " " + tid;
                if (!rec.items_failed.empty()) {
                    part += " (" + std::to_string(rec.items_failed.size()) + " failed)";
                }
                outcome.type_summaries.push_back(std::move(part));
                if (tid != "songs" && !rec.files.empty()) built_any_game_asset = true;
                next.types[tid] = std::move(rec);
            }

            // Clear file lists of any types that were turned off so the staged layer stays accurate.
            for (auto& [tid, rec] : next.types) {
                if (!rec.enabled) {
                    rec.recipe_version = 0;
                    rec.items_built.clear();
                    rec.items_skipped.clear();
                    rec.items_failed.clear();
                    rec.files.clear();
                }
            }

            const std::string write_err = ci::WriteManifest(staged / "manifest.json", next);
            if (!write_err.empty()) {
                fs::remove_all(staged, ec);
                outcome.error = write_err;
                job->outcomes.push_back(std::move(outcome));
                continue;
            }

            // Launcher swaps immediately. In game: a fresh songs-only import with no
            // game-layer assets swaps immediately and hot-adds via AddLivePackages;
            // any game-layer assets or rebuild over existing content stages for restart.
            const bool fresh_songs_only =
                !built_any_game_asset && !target.had_existing_songs && !target.had_existing_game &&
                target.preserved_types.empty();
            if (in_game && !fresh_songs_only) {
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
                            outcome.added_song_files.push_back(live_root / rex::string::to_path(f.path));
                        }
                    }
                }
            }
            job->outcomes.push_back(std::move(outcome));
        }

        if (any_songs) fs::remove(skip_file, ec);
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
                if (host_.note) host_.note("Canceling import...", true);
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
            if (host_.note) host_.note("Python runtime download canceled", false);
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
            if (host_.note) host_.note("Scan canceled", false);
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
        if (host_.songs_only) {
            std::erase_if(done->identified,
                          [](const ci::CopyInfo& info) { return info.game != "rb1" && info.game != "rb2"; });
        }
        if (done->identified.empty() && host_.songs_only) {
            if (host_.show_box) {
                host_.show_box(Box{.title = "Not Rock Band 1 or 2",
                                   .lines = {ShortLeaf(rex::string::PathToUTF8(done->picked_path)) +
                                             " isn't an Xbox 360 copy of Rock Band 1 or 2."},
                                   .options = {"OK"},
                                   .cancel = 0});
            }
            return;
        }
        if (done->identified.empty()) {
            if (host_.show_box) {
                host_.show_box(Box{
                    .title = "No supported Xbox 360 copy found",
                    .lines = {"Nothing in " + ShortLeaf(rex::string::PathToUTF8(done->picked_path)) +
                              " was recognized as an Xbox 360 copy of Rock Band 1, Rock Band 2, "
                              "Guitar Hero II, III, Aerosmith, World Tour, Metallica, Van Halen, "
                              "5, Warriors of Rock, or Band Hero."},
                    .options = {"OK"},
                    .cancel = 0,
                });
            }
            return;
        }
        std::string added_names;
        std::vector<std::string> added_games;
        for (const ci::CopyInfo& info : done->identified) {
            ci::Manifest m = ci::ReadGameManifest(folder_, info.game).value_or(ci::Manifest{});
            m.schema_version = ci::kSchemaVersion;
            m.game = info.game;
            m.copy = info;
            for (const auto& spec : SpecsForGame(info.game)) {
                if (!m.types.contains(spec.id)) {
                    ci::TypeRecord rec;
                    rec.enabled = !host_.songs_only || spec.id == "songs";
                    m.types[spec.id] = std::move(rec);
                }
                if (host_.songs_only && spec.id == "songs") m.types[spec.id].enabled = true;
            }
            const std::string err = ci::WriteManifest(ci::ManifestPath(folder_, info.game), m);
            if (!err.empty()) {
                REXLOG_WARN("Content import: couldn't write manifest for {}: {}", info.game, err);
                continue;
            }
            if (!added_names.empty()) added_names += " and ";
            added_names += info.display_name.empty() ? DisplayNameForGame(info.game) : info.display_name;
            added_games.push_back(info.game);
        }
        Reload();
        if (host_.changed) host_.changed();
        if (host_.songs_only) {
            const bool all_in = std::ranges::all_of(added_games, [this](const std::string& game) {
                const auto e = std::ranges::find(entries_, game, &GameEntry::game);
                return e != entries_.end() && TypesToBuildFor(*e, false).empty();
            });
            if (added_games.empty()) {
                if (host_.note) host_.note("Couldn't save the copy's details", false);
            } else if (all_in) {
                if (host_.note) host_.note(added_names + "'s songs are already imported", true);
            } else {
                ConfirmAndStartBuild(added_games, false);
            }
            return;
        }
        if (host_.note && !added_names.empty()) {
            host_.note("Added " + added_names, true);
        }
        return;
    }

    // Build job finished
    Reload();
    if (host_.changed) host_.changed();
    if (done->cancelled) {
        if (host_.note) host_.note("Import canceled; existing content stays intact", false);
        return;
    }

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
            std::string line = name + ": ";
            for (size_t i = 0; i < o.type_summaries.size(); ++i) {
                if (i) line += ", ";
                line += o.type_summaries[i];
            }
            if (o.type_summaries.empty()) line += "up to date";
            summary_lines.push_back(line + ".");
        }
    }
    if (!hot_files.empty() && host_.on_songs_added) {
        host_.on_songs_added(std::move(hot_files));
        summary_lines.push_back("New songs were added to Quickplay and are ready without restarting.");
    } else if (any_staged) {
        summary_lines.push_back("New or rebuilt game content applies at the next start.");
    }
    if (!shadowed_.empty()) {
        summary_lines.push_back(
            shadowed_.size() == 1
                ? "1 older loose file overrides this import. Use 'Resolve file conflicts' to back "
                  "it up."
                : std::to_string(shadowed_.size()) +
                      " older loose files override this import. Use 'Resolve file conflicts' to "
                      "back them up.");
    }

    if (summary_lines.empty()) return;

    Box box;
    box.title = host_.songs_only ? "Songs imported" : "Content Import finished";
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

namespace {

namespace ch = band3::content::clonehero;

std::string Songs(size_t n) { return std::to_string(n) + (n == 1 ? " song" : " songs"); }

// the player hasn't agreed to the download, and the songs need it (in the
// launcher, where none are looked for, only once they've said no)
bool AwaitsAnswer(const ch::Status& s) {
    if (s.runtime_ready) return false;
    return s.blocker == ch::Blocker::kNeedsAnswer || s.blocker == ch::Blocker::kDeclined ||
           (!s.in_game && s.settings.consent == ch::Consent::kNo);
}

}  // namespace

void ContentImportFlow::RefreshCloneHero(bool now) {
    const auto t = std::chrono::steady_clock::now();
    // in game it's a copy of what the conversion keeps; in the launcher the
    // manifest is read again
    const auto every = host_.where == Where::kInGame ? std::chrono::seconds(1) : std::chrono::seconds(5);
    if (!now && t - clonehero_read_ < every) return;
    clonehero_read_ = t;
    clonehero_ = folder_.empty() ? ch::Status{} : ch::CurrentStatus(folder_);
}

std::string ContentImportFlow::CloneHeroStatusLine() const {
    const ch::Status& s = clonehero_;
    std::string line;
    if (s.settings.rebuild_pending) line = "Rebuild all at the next start. ";
    if (!s.in_game) {
        line += std::to_string(s.converted) + " converted";
        if (!s.left_out.empty()) line += ", " + std::to_string(s.left_out.size()) + " left out";
        line += ". The songs in your content folders are found and converted while the game runs";
        if (s.settings.paused) line += " (paused now)";
        if (s.settings.consent == ch::Consent::kNo && !s.runtime_ready) {
            line += "; you said no to downloading the converter, so they're left out";
        }
        return line + ".";
    }
    if (s.looking) return line + "Looking for songs in your content folders...";
    if (s.downloading) {
        return line + "Downloading the converter: " + FormatMb(uint64_t(std::max<int64_t>(s.received, 0))) + " / " +
               FormatMb(uint64_t(std::max<int64_t>(s.download_total, 0))) + ".";
    }
    if (s.converting) {
        line += "Converting " + std::to_string(s.done) + " of " + std::to_string(s.total);
        if (!s.item.empty()) line += ": " + s.item;
        return line + " \xC2\xB7 " + std::to_string(s.converted) + " converted, " +
               std::to_string(s.left_out.size()) + " left out.";
    }
    if (s.found_known && s.found == 0 && s.converted == 0) {
        return line + "None in your content folders. A folder holding song.ini and notes.mid or notes.chart, "
                      "or a .sng file, is one; band3 converts each, once, without changing it.";
    }
    line += std::to_string(s.found) + " found, " + std::to_string(s.converted) + " converted, " +
            std::to_string(s.left_out.size()) + " left out";
    switch (s.blocker) {
    case ch::Blocker::kPaused:
        line += ". Paused: " + Songs(s.waiting) + " wait";
        break;
    case ch::Blocker::kNeedsAnswer:
        line += ". " + Songs(s.waiting) + " wait for your answer about downloading the converter: choose Songs";
        break;
    case ch::Blocker::kDeclined:
        line += ". " + Songs(s.waiting) + " left out, as you said no to downloading the converter; choose Songs to "
                "be asked again";
        break;
    case ch::Blocker::kUnsupported:
    case ch::Blocker::kProblem:
        line += ". " + Songs(s.waiting) + " not converted: " + s.problem;
        break;
    case ch::Blocker::kNone:
        if (s.waiting) line += ", " + Songs(s.waiting) + " still to convert";
        break;
    }
    if (s.next_start) line += ". " + Songs(s.next_start) + " changed: converted again at the next start";
    return line + ".";
}

std::string ContentImportFlow::CloneHeroValue() const {
    const ch::Status& s = clonehero_;
    if (s.converting) return std::to_string(s.done) + "/" + std::to_string(s.total);
    if (s.in_game && AwaitsAnswer(s) && s.waiting) return "Ask";
    return std::to_string(s.converted);
}

std::string ContentImportFlow::CloneHeroPauseValue() const { return clonehero_.settings.paused ? "On" : "Off"; }

std::string ContentImportFlow::CloneHeroRebuildValue() const {
    return clonehero_.settings.rebuild_pending ? "Next start" : "Rebuild";
}

std::string ContentImportFlow::CloneHeroAbout() const {
    std::string about =
        "Converts Clone Hero and YARG songs (folders with song.ini and notes.mid/notes.chart, or "
        ".sng files) in your song folders into packages in your user data folder without modifying "
        "the originals. Updated songs re-convert automatically; skipped songs list their reason.";
    if (AwaitsAnswer(clonehero_)) {
        about += "\n\nConverting requires a one-time download (shared with Content Import). Select "
                 "to review.";
    }
    return about;
}

std::string ContentImportFlow::CloneHeroPauseAbout() const {
    return "Pauses background conversion (useful when adding a large library). Already converted "
           "songs stay in the Music Library.";
}

std::string ContentImportFlow::CloneHeroRebuildAbout() const {
    return "Re-converts all Clone Hero and YARG songs on the next launch. Your scores are kept.";
}

void ContentImportFlow::AskCloneHeroOnce() {
    if (host_.where != Where::kInGame || clonehero_asked_) return;
    if (clonehero_.blocker != ch::Blocker::kNeedsAnswer || !clonehero_.waiting) return;
    if (host_.current_box && host_.current_box()) return;
    clonehero_asked_ = true;
    AskCloneHeroDownload();
}

void ContentImportFlow::AskCloneHeroDownload() {
    clonehero_asked_ = true;
    const auto artifact = ci::PinnedRuntimeForCurrentPlatform();
    if (!artifact) {
        if (host_.show_box) {
            host_.show_box(Box{.title = "Not available on this platform",
                               .lines = {"Content Import has no Python runtime for this platform, so Clone Hero "
                                         "and YARG songs can't be converted."},
                               .options = {"OK"},
                               .cancel = 0});
        }
        return;
    }
    const ch::Status& s = clonehero_;
    Box box;
    box.title = "Convert Clone Hero and YARG songs?";
    box.lines = {
        "",
        "That needs a one-time download of Python " + artifact->python_version + " and its packages (" +
            FormatMb(artifact->TotalDownloadBytes()) + " from " + artifact->source +
            "), as Content Import's does. band3 verifies every SHA-256 and keeps it in your user data folder.",
    };
    if (s.in_game && s.waiting) {
        box.lines[0] = Songs(s.waiting) + " in your content folders are made for Clone Hero or YARG. band3 converts "
                       "each, once, into a package in your user data folder; the songs themselves aren't changed.";
    } else {
        box.lines[0] = "Songs in your content folders made for Clone Hero or YARG are converted, each once, into a "
                       "package in your user data folder, while the game runs; the songs themselves aren't changed.";
    }
    box.options = {"Download and convert", "No, leave them out"};
    box.cancel = 1;
    box.chosen = [this](int choice) {
        const bool yes = choice == 0;
        const std::string err = ch::SetConsent(folder_, yes);
        RefreshCloneHero(true);
        if (!err.empty()) {
            if (host_.note) host_.note(err, false);
            return;
        }
        if (!host_.note) return;
        if (!yes) {
            host_.note("Clone Hero songs left out; choose Songs to be asked again", false);
        } else if (host_.where == Where::kInGame) {
            host_.note("Downloading the converter; songs appear in the Music Library as they're converted", true);
        } else {
            host_.note("Clone Hero songs are converted when the game starts", true);
        }
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::ActivateCloneHero() {
    Refresh();
    RefreshCloneHero(true);
    if (folder_.empty()) return;
    if (AwaitsAnswer(clonehero_) && (!clonehero_.in_game || clonehero_.waiting)) {
        AskCloneHeroDownload();
        return;
    }
    ShowCloneHeroSongs();
}

void ContentImportFlow::ShowCloneHeroSongs() {
    const ch::Status& s = clonehero_;
    Box box;
    box.title = "Clone Hero and YARG songs";
    box.lines = {CloneHeroStatusLine()};
    std::vector<std::function<void()>> actions;
    // the left out, each with its reason; choosing one opens its folder
    constexpr size_t kShown = 40;
    for (size_t i = 0; i < s.left_out.size() && i < kShown; i++) {
        const ch::LeftOutSong& song = s.left_out[i];
        box.options.push_back(song.title);
        box.details.push_back(song.reason);
        fs::path where = ch::SourcePath(song.source);
        std::error_code ec;
        if (!fs::is_directory(where, ec)) where = where.parent_path();
        actions.push_back([this, where] {
            if (host_.open_log) host_.open_log(where);
        });
    }
    if (s.left_out.size() > kShown) {
        box.lines.push_back("And " + std::to_string(s.left_out.size() - kShown) + " more left out: the log has them all.");
    }
    if (!s.last_log.empty() && host_.open_log) {
        box.options.push_back("Open the last log");
        box.details.push_back(rex::string::PathToUTF8(s.last_log.filename()));
        const fs::path log = s.last_log;
        actions.push_back([this, log] { host_.open_log(log); });
    }
    if (s.settings.consent == ch::Consent::kNo && !s.runtime_ready) {
        box.options.push_back("Ask about the download again");
        box.details.push_back("");
        actions.push_back([this] { AskCloneHeroDownload(); });
    }
    box.options.push_back("Back");
    box.details.push_back("");
    actions.push_back([] {});
    // details (the reasons) only with songs left out: they make the box wide
    if (s.left_out.empty()) box.details.clear();
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [actions = std::move(actions)](int choice) {
        if (choice >= 0 && size_t(choice) < actions.size()) actions[size_t(choice)]();
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void ContentImportFlow::ToggleCloneHeroPause() {
    if (folder_.empty()) return;
    const bool paused = !clonehero_.settings.paused;
    const std::string err = ch::SetPaused(folder_, paused);
    RefreshCloneHero(true);
    if (!err.empty()) {
        if (host_.note) host_.note(err, false);
    } else if (host_.note) {
        host_.note(paused ? "Converting Clone Hero songs paused" : "Converting Clone Hero songs goes on", true);
    }
}

void ContentImportFlow::CloneHeroRebuild() {
    if (folder_.empty()) return;
    if (clonehero_.settings.rebuild_pending) {
        const std::string err = ch::RequestRebuildAll(folder_, false);
        RefreshCloneHero(true);
        if (host_.note) host_.note(err.empty() ? "Rebuild all taken back" : err, err.empty());
        return;
    }
    Box box;
    box.title = "Rebuild every Clone Hero song?";
    box.lines = {
        "At the next start, before the game opens any of them, band3 deletes the " + Songs(clonehero_.converted) +
            " it converted and converts every one again. Scores stay: each keeps its song_id.",
        "Until they're converted again they aren't in the Music Library.",
    };
    box.options = {"Rebuild all at the next start", "Cancel"};
    if (host_.where == Where::kInGame && host_.restart) box.options.insert(box.options.begin() + 1, "Rebuild all and restart now");
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [this](int choice) {
        if (choice == int(host_.where == Where::kInGame && host_.restart ? 2 : 1)) return;
        const std::string err = ch::RequestRebuildAll(folder_, true);
        RefreshCloneHero(true);
        if (!err.empty()) {
            if (host_.note) host_.note(err, false);
            return;
        }
        if (choice == 1 && host_.restart) {
            host_.restart();
        } else if (host_.note) {
            host_.note("Every Clone Hero song is converted again at the next start", true);
        }
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

}  // namespace band3::launcher::ui
