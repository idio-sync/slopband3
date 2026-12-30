#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <rex/ui/imgui_dialog.h>
#include "game_data_check.h"
#include "generated_rows.h"
#include "instrument_view.h"
#include "launcher_cvars.h"
#include "launcher_settings.h"
#include "src/Net/update_release.h"
#include "ui/controllers_screen.h"
#include "ui/drop_box.h"
#include "ui/find_game_screen.h"
#include "ui/game_version_screen.h"
#include "ui/hub_screen.h"
#include "ui/settings_screen.h"
#include "ui/characters_screen.h"
#include "ui/party_items_screen.h"
#include "ui/play_with_screen.h"
#include "ui/ready_screen.h"
#include "ui/report_screen.h"
#include "ui/songs_screen.h"
#include "ui/steam_flow.h"
#include "ui/videos_screen.h"
#include "ui/skin.h"
#include "ui/widget_gallery.h"

namespace band3::launcher {

// What the launcher needs from the app (Band3App).
struct LauncherHost {
    // band3.toml, where Save writes
    std::filesystem::path config_path;
    // the folders the folder settings fall back to (OnFinalizePaths' defaults)
    PathDefaults path_defaults;
    // what relative folders are relative to (IniAnchor)
    std::filesystem::path anchor;
    // the game data folder the game would start with now
    std::function<std::filesystem::path()> game_data_root;
    // the user data folder, the same way
    std::function<std::filesystem::path()> user_data_root;
    // the refresh rate of the window's display, in Hz (0 when unknown); the
    // launcher paces itself to it, since nothing else does before the game runs
    std::function<double()> refresh_rate;
    // the game window's native handle (an HWND), for which monitor it's on
    std::function<void*()> native_window;
    // Play, once the "Starting" frame is on screen: starts the game, or with
    // `restart` (RestartsForInput) starts band3 again straight into the game
    // and quits this one. Runs inside the launcher's draw, so it defers
    // removing the launcher and building the runtime.
    std::function<void(bool restart)> start_game;
    // quits band3 without starting the game; runs inside the draw too
    std::function<void()> quit;
    // the drawer the RB3 textures are made with (ui/skin.h); null until there is one
    std::function<rex::ui::ImmediateDrawer*()> immediate_drawer;
    // the crashed run the player asked to report (crash_trace::
    // ShowLastCrashNotice): opens on Report a Bug; "" for none
    std::string report_crash;
};

// The launcher: band3's screens before the game starts (Band3App::
// OnFinalizePaths), after Rock Band 3's menus: the hub (Play, Settings, Music
// Videos, Test Controllers, Quit, and Set Up Rock Band 3 while there's no game
// to play), setting the game up (the copy, its version, what the player plays
// with, then Ready to play), the Settings screen with every category, and
// Starting. Setup opens by itself while there's no game. Driven with the mouse, the keyboard or a controller; Start plays from any of them.
// Every edit is applied to its cvar at once; leaving Settings, or Play, saves
// the overrides to band3.toml.
//
// Band3App owns it and removes it itself: ImGuiDialog::Close() deletes the
// dialog it's called on.
class LauncherDialog : public rex::ui::ImGuiDialog {
public:
    // Builds the settings model, so call it before anything sets a setting:
    // the sources the model records then are what lock a setting.
    LauncherDialog(rex::ui::ImGuiDrawer* imgui_drawer, LauncherHost host);
    ~LauncherDialog() override;

    // settings changed since the last save, the startup box too; quitting
    // asks first while there are. Reads the model only, so the window's close
    // request can ask.
    bool HasUnsavedChanges() const;

    // the settings are still being edited: Play hasn't been pressed
    bool IsEditing() const { return stage_ == Stage::kEditing; }

    // the window's close button: asks first while there are unsaved changes,
    // otherwise quits
    void RequestQuit();

    // an update is being installed: band3's files are moving, so the window
    // doesn't close until it's done (and band3 restarts). Or Steam is closed
    // for its list of games to be written, and has to start again first.
    bool IsInstalling() const;

    // an update under way (launcher_dialog.cpp), shared with the thread it runs on
    struct UpdateJob;

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    enum class Stage {
        kEditing,
        // Play was pressed: "Starting" is drawn, then start_game is called
        kStarting,
        kStarted,
    };
    // what the editing stage shows
    enum class View {
        kHub,
        kSettings,
        kFindGame,
        kGameVersion,
        kPlayWith,
        kReady,
        kSongs,
        kTestControllers,
        kVideos,
        kCharacters,
        kPartyItems,
        kReport,
    };
    void ShowHub();
    // shows a screen (Settings at `category`)
    void Show(View view, std::optional<Category> category = std::nullopt);
    // opens a screen from the one showing; Back on it comes back here.
    // Opening the screen this one was opened from goes back to it.
    void Open(View to, std::optional<Category> category = std::nullopt);
    // Back on `from`: the screen it was opened from, the menu at first
    void Back(View from);
    // where Back on `from` goes: "Back to menu", "Back to Settings"
    std::string BackLabel(View from) const;
    void Pick(ui::HubItem item);
    // setting the game up, at what it needs: the copy, or the version for it
    void SetUp();
    // the copy the player picked: "" once it's in use (or its box is up), or
    // why it can't be
    std::string UseCopy(const std::filesystem::path& picked);
    void KeepCopy(const std::filesystem::path& copy, const std::string& version);
    // the version picked: "" when the game can be played with it, or why not
    std::string UseVersion(const std::string& version);
    // the game can be played: setup's controls step when it's needed, then Ready
    // to play; or back to Settings, when the copy was picked from there
    void AfterGame();
    // whether setup asks what to play with: no instrument is plugged in, and
    // band3 hasn't been played on this PC (then the player knows)
    bool AsksControls() const;
    bool HasInstrument() const;
    // a gamepad, not an instrument, is plugged in
    bool HasGamepad() const;
    // setup's steps for the strip, with `now` showing; none outside setup
    std::optional<ui::SetupSteps> Steps(View now) const;
    // Ready to play's: the copy, the version, the controls and the songs
    std::vector<ui::ReadyRow> ReadyRows();
    // opens one of setup's steps from Ready to play, which comes after it again
    void Change(View step);
    // More songs' folder, added to the song folders; "" or why it isn't
    std::string AddSongFolder(const std::filesystem::path& folder);
    // the settings OpenGame goes by, as they are now
    void ApplyVersionSettings();
    // Quit, asking first when changes are kept unsaved
    void Quit();
    // the update check, as update_check says: started, or (if `may_ask`)
    // asked about, when there's anything here to check for
    void StartUpdateCheck(bool may_ask);
    // the Deluxe newer than one of this commit, asked for only as
    // update_check allows
    std::optional<update::DeluxeNews> NewerDeluxe(std::string_view commit) const;

    // the newer nightly as the hub offers it: Update now, or Get update and
    // why not, worked out once per release
    std::optional<ui::HubUpdate> UpdateForHub();
    // Update now: saves the settings, then BeginUpdate
    void UpdateNow();
    // downloads and installs `release` on a thread of its own, behind a box
    // with its progress and Cancel
    void BeginUpdate(const update::Release& release);
    // each frame while an update runs: its progress into the box, and once
    // it's done, band3 restarted into it or a box saying why not
    void PollUpdate();
    // Settings > Game's Go back: asks, saves the settings, then GoBackNow
    void AskGoBack();
    void GoBackNow();
    // after an update or going back has installed another build: restarts
    // band3 into it on the hub, or says to start it again
    void RestartInstalled(bool from_settings);
    // Add to Steam, picked on Settings or on Ready to play: its boxes show there
    void AddToSteam();
    // the box saying why Play and updating are refused while install_broken_
    void ShowInstallBroken();

    // sleeps until the display's next refresh is due
    void Pace();

    void DrawStarting(ImGuiIO& io);

    // Play, saved (or kept unsaved): asks first when the game data check
    // fails, then Begin()
    void Play();
    // moves on to the Starting frame
    void Begin();
    // writes band3.toml and logs how it went
    SaveResult Save();

    LauncherHost host_;
    RexCvarStore store_;
    // band3's settings the table doesn't have, from the registry
    std::unique_ptr<GeneratedRows> generated_;
    // the table, then the generated rows
    std::vector<Setting> table_;
    SettingsModel model_;
    Stage stage_ = Stage::kEditing;
    View view_ = View::kHub;
    // the screen each was opened from
    std::map<View, View> opened_from_;
    int starting_frames_ = 0;
    // Play restarts band3 for a new input backend (RestartsForInput)
    bool restart_ = false;
    // the last save failed
    bool save_failed_ = false;
    // in setup, from the menu: its steps follow one another
    bool setting_up_ = false;
    // setup has its controls step
    bool controls_step_ = false;
    // its Continue was pressed: it shows what was chosen from then on
    bool controls_chosen_ = false;
    // a step opened from Ready to play goes back to it
    bool changing_ = false;
    // the update check's question waits for the menu: setup opened instead
    bool ask_updates_later_ = false;

    // an update under way, until it's done
    std::shared_ptr<UpdateJob> update_job_;
    // UpdateForHub's, for the release named
    std::optional<ui::HubUpdate> hub_update_;
    std::string hub_update_tag_;
    // the commit Settings' Go back goes back to; "" for none
    std::string go_back_commit_;
    // update/swap.toml was there as the launcher opened: this start couldn't
    // undo an update that was cut off, so Play and updating are refused
    bool install_broken_ = false;

    // the controller tester; its readings also drive the navigation
    DevicePanel device_panel_;

    // the RB3 textures, the Settings screen, and the page of every widget
    // (Ctrl+Shift+G or BAND3_LAUNCHER_GALLERY=1)
    std::unique_ptr<ui::Skin> skin_;
    std::unique_ptr<ui::HubScreen> hub_;
    std::unique_ptr<ui::SettingsScreen> screen_;
    std::unique_ptr<ui::FindGameScreen> find_;
    std::unique_ptr<ui::GameVersionScreen> version_;
    std::unique_ptr<ui::PlayWithScreen> play_with_;
    std::unique_ptr<ui::ReadyScreen> ready_;
    std::unique_ptr<ui::SteamFlow> steam_;
    // where Add to Steam was picked: Ready to play, or else Settings
    bool steam_on_ready_ = false;
    std::unique_ptr<ui::SongsScreen> songs_;
    // the question about a big folder dropped on the window, over any screen
    ui::DropBox drop_box_;
    std::unique_ptr<ui::ControllersScreen> controllers_;
    std::unique_ptr<ui::VideosScreen> videos_;
    std::unique_ptr<ui::CharactersScreen> characters_;
    std::unique_ptr<ui::PartyItemsScreen> party_items_;
    std::unique_ptr<ui::ReportScreen> report_;
    std::unique_ptr<ui::WidgetGallery> gallery_;
    bool show_gallery_ = false;

    // frame pacing
    std::chrono::steady_clock::time_point last_frame_{};
    std::chrono::steady_clock::time_point next_refresh_query_{};
    double refresh_hz_ = 60.0;
};

}
