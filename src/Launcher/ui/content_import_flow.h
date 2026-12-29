#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "box.h"
#include "settings_rows.h"
#include "src/Content/clonehero_import.h"
#include "src/Content/content_import.h"
#include "src/Content/content_import_runtime.h"
#include "src/Launcher/launcher_settings.h"

// The Settings screen's Content Import category (Category::kImport): adding
// Xbox 360 copies of Rock Band 1 & 2, downloading the pinned Python + NumPy
// runtime on first use, importing/rebuilding/removing disc songs and game
// assets (venues, movies, sounds, clothes, characters) with live progress and
// cancel, hot-adding newly imported songs in game, and backing up shadowed
// hand-copied drop-in files.

namespace band3::launcher::ui {

struct ContentImportHost {
    Where where = Where::kLauncher;
    // setup's: Rock Band 1 and 2 only, their songs only, imported as soon as
    // they're picked
    bool songs_only = false;
    std::function<std::filesystem::path()> user_data_root;
    std::function<std::filesystem::path()> game_data_root;
    std::function<std::filesystem::path()> legacy_imports_folder;
    // resolved content_folders (excluding imports/), for skipping already-owned export songs
    std::function<std::vector<std::filesystem::path>()> content_folders;
    std::function<void(Box)> show_box;
    std::function<Box*()> current_box;
    std::function<void()> close_box;
    // a line on the screen's strip; good or bad
    std::function<void(std::string, bool good)> note;
    // native folder / file dialogs (answers come back through Picked)
    std::function<void()> pick_folder;
    std::function<void()> pick_file;
    // opens a log file or folder in the OS
    std::function<void(const std::filesystem::path&)> open_log;
    // in game: restarts band3 now (empty in launcher)
    std::function<void()> restart;
    // in game: announces newly imported STFS packages to live_content without restarting
    std::function<void(std::vector<std::filesystem::path>)> on_songs_added;
    // copies were added, or an import finished: what's on disk has changed
    std::function<void()> changed;
};

class ContentImportFlow {
public:
    explicit ContentImportFlow(ContentImportHost host);
    ~ContentImportFlow();
    ContentImportFlow(const ContentImportFlow&) = delete;
    ContentImportFlow& operator=(const ContentImportFlow&) = delete;

    // Polls background jobs and reloads manifests when the user data folder changes.
    void Refresh();
    // reads the manifests again at the next Refresh: another flow changed them
    void Reread() { loaded_ = false; }
    // the game's ("rb1") songs have been imported
    bool HasSongs(std::string_view game) const;

    // Builds the current RowOptions snapshot for Category::kImport.
    void FillRowOptions(RowOptions& options) const;

    // Row value / detail text for SettingsScreen.
    std::string AddCopyValue() const;
    std::string ImportAllValue() const;
    std::string ShadowedValue() const;
    std::string TypeValue(int encoded_index) const;
    std::string ActionValue(int game_index) const;

    std::string AddCopyAbout() const;
    std::string ImportAllAbout() const;
    std::string ShadowedAbout() const;
    std::string TypeAbout(int encoded_index) const;
    std::string ActionAbout(int game_index) const;

    // Row activations (A / left / right).
    void AddCopy();
    void ImportAll();
    void ResolveShadowed();
    void ToggleType(int encoded_index);
    void ActivateGameAction(int game_index);

    // Native folder/file picker callback.
    void Picked(const std::filesystem::path& path);

    // The Clone Hero and YARG songs entry (src/Content/clonehero_import.h):
    // its rows' values and descriptions, and what they do
    std::string CloneHeroValue() const;
    std::string CloneHeroPauseValue() const;
    std::string CloneHeroRebuildValue() const;
    std::string CloneHeroAbout() const;
    std::string CloneHeroPauseAbout() const;
    std::string CloneHeroRebuildAbout() const;
    // the found, converted and left out songs; or, while the player hasn't
    // agreed to the converter's download, the question again
    void ActivateCloneHero();
    void ToggleCloneHeroPause();
    void CloneHeroRebuild();
    // the Content Import page is showing: in game, the first time songs wait
    // for the player's answer, it's asked (once a run)
    void AskCloneHeroOnce();

    bool IsRunning() const;
    // what it's doing now: "Rock Band 2 songs 12/84"
    std::string ProgressSummary() const;
    // Prompts when leaving Settings or pressing Play while an import is active.
    // Calls `proceed` if the user chooses to keep it running in the background or
    // after cancelling.
    void ConfirmLeaveWhileRunning(std::function<void()> proceed);

    struct Job;

private:
    struct GameEntry {
        std::string game;
        content_import::Manifest manifest;
        bool copy_exists = false;
        content_import::GameStatus status;
        std::filesystem::path last_log;
    };

    void Reload();
    void PollJob();
    void FinishJob(std::shared_ptr<Job> done);

    // Controller-friendly in-app browser over drives, folders, and .iso files
    void OpenDriveBrowser(std::optional<std::filesystem::path> folder);

    // Runtime check + consent before running identify or build
    void EnsureRuntimeThen(std::function<void()> after_ready);
    void StartRuntimeDownload(std::function<void()> after_ready);

    // Background job launchers
    void StartIdentify(const std::filesystem::path& path);
    void StartBuild(const std::vector<std::string>& games, bool force_rebuild_all);
    void ConfirmAndStartBuild(const std::vector<std::string>& games, bool force_rebuild_all);
    void ShowProgressBox();
    void AskRemove(const GameEntry& entry);
    void ExecuteRemove(const std::string& game);
    void CommitToggle(const std::string& game, const std::string& type_id, bool turn_on,
                      bool cascade_off);

    bool Rb2ProvidesSounds() const;
    std::string CurrentRb2Fingerprint() const;
    std::vector<std::string> TypesToBuildFor(const GameEntry& entry, bool force_rebuild_all) const;
    std::vector<std::string> PendingGames() const;
    const GameEntry* EntryAt(int game_index) const;
    GameEntry* EntryAt(int game_index);
    float ProgressFraction() const;

    // reads the Clone Hero songs' status again (at most every second or so,
    // unless `now`)
    void RefreshCloneHero(bool now);
    std::string CloneHeroStatusLine() const;
    void AskCloneHeroDownload();
    void ShowCloneHeroSongs();

    ContentImportHost host_;
    std::filesystem::path folder_;
    std::filesystem::path game_data_folder_;
    uint64_t versions_ = 0;  // content::VersionRevision when it was read
    std::string rb3_fingerprint_;
    bool loaded_ = false;
    std::vector<GameEntry> entries_;
    std::vector<content_import::ShadowedFile> shadowed_;
    content_import::PendingState pending_;
    std::shared_ptr<Job> job_;
    bool progress_box_open_ = false;
    std::function<void()> after_runtime_ready_;
    content::clonehero::Status clonehero_;
    std::chrono::steady_clock::time_point clonehero_read_{};
    bool clonehero_asked_ = false;
};

}  // namespace band3::launcher::ui
