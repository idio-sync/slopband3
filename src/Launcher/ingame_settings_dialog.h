#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include "src/Input/instruments.h"
#include "src/Input/menu_shortcut.h"
#include "calibration_keeper.h"
#include "device_view_model.h"
#include "generated_rows.h"
#include "launcher_cvars.h"
#include "launcher_settings.h"
#include "ui/online_model.h"
#include "ui/online_overlay.h"
#include "ui/pause_screen.h"
#include "ui/profiles_screen.h"
#include "ui/report_screen.h"
#include "ui/rooms_screen.h"
#include "ui/settings_screen.h"
#include "ui/calibration_screen.h"
#include "ui/characters_screen.h"
#include "ui/drop_box.h"
#include "ui/party_items_screen.h"
#include "ui/text_entry_screen.h"
#include "ui/videos_screen.h"
#include "ui/skin.h"

namespace band3::launcher {

// Online play, as the in-game UI reaches it (Band3App wires these to
// src/Net/discord.h, src/Net/liveless_rooms.h and src/Net/lan_play.h): the
// UI holds no networking of its own. Each is called on the UI thread, every
// frame for the statuses; none waits on the network.
struct OnlineHost {
    // Discord's Ask to Join: its status, nullopt while Discord isn't running;
    // answering a waiting request by its user ID (an error, or empty)
    std::function<std::optional<discord_join::Status>()> discord_status;
    std::function<std::string(const std::string& user_id, bool accept)> discord_answer;
    // Liveless Rooms: whether it's on (the Esc menu's ROOMS), its status, a
    // join by code, connecting again and checking the port again (each an
    // error, or empty)
    std::function<bool()> rooms_on;
    std::function<rooms::Status()> rooms_status;
    std::function<std::string(const std::string& code)> rooms_join;
    std::function<std::string()> rooms_reconnect;
    std::function<std::string()> rooms_check_port;
    // the overshell's Invite Friends asked for the Rooms menu; true once a request
    std::function<bool()> rooms_requested;
    // LAN Play: whether it's on (liveless, which also opens the Rooms menu and
    // the Esc menu's ROOMS with Rooms off), its status (lan::GetStatus) and a
    // join of a host it heard, by session (an error, or empty)
    std::function<bool()> lan_on;
    std::function<lan::Status()> lan_status;
    std::function<std::string(uint64_t session)> lan_join;
    // Liveless' join from outside the game's menus (liveless_join::GetStatus):
    // a LAN join's banners follow its wait for the game to go online
    std::function<ui::JoinWait()> join_wait;
    // what LAN Play does first (the pause menu's, and Rooms' LAN GAMES):
    // whether the game is online, and taking it online (online::GoOnline: an
    // error, or empty once asked)
    std::function<bool()> game_online;
    std::function<std::string()> go_online;
    // the port this game plays online on (liveless_port)
    std::function<int()> liveless_port;
};

// What the in-game settings need from the app (Band3App).
struct InGameHost {
    // Known once OnFinalizePaths has the folders, after the dialog is made, so
    // asked for when the settings first open:
    // band3.toml, where Save writes
    std::function<std::filesystem::path()> config_path;
    // the folders the folder settings fall back to (OnFinalizePaths' defaults)
    std::function<PathDefaults()> path_defaults;
    // what relative folders are relative to (IniAnchor)
    std::function<std::filesystem::path()> anchor;
    // the game data folder the game runs with
    std::function<std::filesystem::path()> game_data_root;
    // the user data folder the game runs with
    std::function<std::filesystem::path()> user_data_root;
    // starts band3 again and closes this one (for an imported save)
    std::function<void()> restart;
    // the game window's native handle (an HWND), for which monitor it's on
    std::function<void*()> native_window;
    // the pause menu's Instrument Lab, and the menu shortcut's Instrument Lab
    // chord (both stick clicks and LB), seen while the menu has the
    // controllers
    std::function<void()> open_instrument_lab;
    // the pause menu's Quit game: closes band3
    std::function<void()> quit;
    // the overshell's PC Menu was picked (on the game thread) since last asked:
    // the pause menu opens
    std::function<bool()> pc_menu_requested;
    // the game asked for the sign-in screen (on the game thread) since last
    // asked, and the screen closed again (src/Hooks/profile_xam.h)
    std::function<bool()> signin_requested;
    std::function<void()> signin_closed;
    // whether a pad's player was in the band as the game asked for it
    std::function<bool(int pad)> signin_playing;
    // a text the game asked for (on the game thread) since last asked, and the
    // answer: the text, or nothing when it was given up (src/Hooks/keyboard_xam.h)
    std::function<std::optional<ui::TextEntry>()> text_requested;
    std::function<void(const std::optional<std::string>&)> text_entered;
    // the drawer the RB3 textures are made with (ui/skin.h)
    std::function<rex::ui::ImmediateDrawer*()> immediate_drawer;
    // notes for the banners since last asked, once a frame: a music video's
    // offset moved with [ and ], an achievement unlocked
    std::function<std::vector<ui::Banner>()> notices;
    // a big folder dropped on the window that needs an answer (drop_runner.h)
    std::function<std::optional<content::drop::Question>()> drop_question;
    // a banner's picture by its icon key (an achievement's), as they draw
    ui::BannerIcon banner_icon;
    OnlineHost online;
};

// band3's pause menu, and band3's settings in game, which its Settings opens.
// Escape (bind_pause_menu) and the menu shortcut open the pause menu: Resume,
// Settings, Calibration, Instrument Lab and Quit game among them. During a song
// it pauses the song under it, as the player's Start would
// (src/Hooks/song_pause.h), and Resume resumes it; elsewhere the game keeps
// running underneath.
//
// The settings are the launcher's Settings screen (ui/settings_screen.h) over
// the dimmed game, from the same table and model, less what reads the devices
// or the microphones the game has (the controller tester, the mic meters).
// Every change applies to its cvar at once; a row whose change waits for the
// next start says so, and the folders the game took as it started are locked.
// Leaving saves band3.toml as the launcher does: only overrides, other keys
// kept. Start goes straight back to the game.
//
// While any of it is open, the game reads no input: it holds the input system's UI blocker, as the Rooms
// panel does, so the keyboard and the controllers drive the menus alone, read
// by the menus themselves. It shows nothing while the launcher is up
// (Band3App doesn't open it).
//
// Always attached; draws nothing while closed. The settings' model is built
// when they first open and kept for the session, so a change kept unsaved is
// still unsaved when they open again.
//
// It's online play's UI too, in the same look: the Liveless Rooms menu
// (ui/rooms_screen.h; F10, the overshell's Invite Friends, the pause menu's
// Rooms), a Discord friend's join request as a box over whatever shows (the
// game, or a menu, whose input it takes first), and the banners at the top
// of the screen that need no answer (ui/online_model.h), which take no input.
class InGameSettingsDialog : public rex::ui::ImGuiDialog {
public:
    InGameSettingsDialog(rex::ui::ImGuiDrawer* imgui_drawer, InGameHost host);
    ~InGameSettingsDialog() override;

    // Escape: opens the pause menu, or goes back a step: from the pause menu
    // to the game, from the settings to the pause menu (saving)
    void TogglePause();
    // F10 (bind_liveless_rooms): opens the Rooms menu, or closes it
    void ToggleRooms();
    // whether one of its menus is up over the game (not just the banners or
    // a join request's box), for overlays that hide under them
    bool Showing() const { return view_ != View::kClosed; }
    // the menus' textures, the game's read and made as they come, for another
    // window in their look (the Instrument Lab); in a dialog's draw
    const ui::Skin& ReadySkin();

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    // what's showing
    enum class View {
        kClosed,
        kPause,
        kSettings,
        // the Music Videos screen, over the game
        kVideos,
        kCharacters,
        // the Party mode items screen
        kPartyItems,
        // the calibration presets, from the pause menu
        kCalibration,
        // the Liveless Rooms menu
        kRooms,
        // the sign-in screen the game asked for, or the pause menu's Profiles
        kProfiles,
        // Report a Bug, from the pause menu
        kReport,
        // a text the game asked for: a name, on the on-screen keyboard
        kTextEntry,
    };
    void SetView(View view);

    // opens the pause menu, pausing a song
    void OpenPause();
    // closes the pause menu, resuming the song it paused
    void Resume();
    void OpenSettings();
    // builds the model the first time the settings open
    void EnsureModel();
    SaveResult Save();

    // the Rooms menu; `from_pause`: its Back goes to the pause menu, else to the game
    void OpenRooms(bool from_pause);
    void CloseRooms();
    // the overshell's LAN Play: the game taken online if it isn't, then the
    // Rooms menu on LAN GAMES, its Back to the game
    // LAN GAMES' list, the game taken online first; `from_pause`: Back goes
    // back to the pause menu
    void OpenLanPlay(ui::OnlineClock::time_point now, bool from_pause);
    // takes the game online for LAN Play if it isn't: true once asked; an
    // error shows as a banner
    bool TakeOnlineForLan(ui::OnlineClock::time_point now);
    // Discord's and Rooms' status this frame: banners, and the request box
    void PollOnline(ui::OnlineClock::time_point now);
    void SyncRequestBox(const discord_join::Status& status);
    // the request box's input, taken before the screen under it sees any;
    // returns whether the mouse clicked this frame
    bool RequestBoxInput(std::span<const NavPad> pads);
    void DrawRequestBox(ImGuiIO& io, bool clicked);
    void DrawBanners(ImGuiIO& io, std::span<const ui::Banner> banners);

    // The input the game doesn't get while a menu is open: takes the UI
    // blocker, so the menus read the keyboard and the controllers alone. Let
    // go of when it closes.
    void HoldInput(ImGuiIO& io, bool hold);
    // every player's controller as navigation, and the shortcut's buttons
    // (controllers only: an instrument's solo frets are stick clicks)
    struct PadReading {
        std::vector<NavPad> nav;
        // the player (0-3) each of nav's readings is
        std::vector<int> users;
        uint16_t chord_buttons = 0;
    };
    PadReading ReadPads();

    InGameHost host_;
    // the host's config_path, from when the settings first opened
    std::filesystem::path config_path_;
    View view_ = View::kClosed;
    // ImGui's frame when the view changed, whose Escape opened it
    int view_frame_ = 0;
    // the window is new this time: centre it and focus it
    bool appearing_ = false;
    // the bind was pressed while a menu was open: go back once the frame
    // knows whether a prompt had Escape
    bool back_requested_ = false;

    RexCvarStore store_;
    std::unique_ptr<GeneratedRows> generated_;
    // the launcher's table, then the generated rows
    std::vector<Setting> table_;
    std::optional<SettingsModel> model_;
    std::unique_ptr<ui::Skin> skin_;
    std::unique_ptr<ui::PauseScreen> pause_;
    std::unique_ptr<ui::SettingsScreen> screen_;
    std::unique_ptr<ui::VideosScreen> videos_;
    std::unique_ptr<ui::CharactersScreen> characters_;
    std::unique_ptr<ui::PartyItemsScreen> party_items_;
    CalibrationKeeper calibrations_;
    std::unique_ptr<ui::CalibrationScreen> calibration_;
    std::unique_ptr<ui::RoomsScreen> rooms_;
    std::unique_ptr<ui::ReportScreen> report_;
    std::unique_ptr<ui::ProfilesScreen> profiles_;
    std::unique_ptr<ui::TextEntryScreen> text_entry_;
    // the profiles were opened by the game's Sign In, not the pause menu
    bool profiles_from_game_ = false;
    bool rooms_from_pause_ = false;

    // the banners, and what makes them
    ui::BannerQueue banners_;
    ui::DiscordBanners discord_banners_;
    ui::RoomsBanners rooms_banners_;
    ui::LanBanners lan_banners_;
    // a Discord friend's join request, one at a time: its box, whose it is,
    // and the request answered and not yet off the worker's queue
    std::optional<ui::Box> request_box_;
    std::string request_user_;
    std::string answered_user_;
    ui::PadActions box_pads_;
    int box_frame_ = -1;
    bool box_back_requested_ = false;
    bool box_keyboard_hints_ = false;
    // the question about a dropped folder; a join request's box comes first
    ui::DropBox drop_box_;

    // HoldInput's state
    bool input_held_ = false;
    bool blocker_taken_ = false;
    input::MenuShortcut shortcut_;
    // each player's controller type (XINPUT SubType), read every couple of
    // seconds: reading it makes the SDK look for devices again
    std::array<std::optional<input::Caps360>, 4> caps_{};
    std::chrono::steady_clock::time_point next_caps_{};
};

}
