#pragma once
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Party mode: for a party or an event, where guests play with instruments and
// pads and the host has the keyboard. While party_mode is on, the menu items
// party_hidden_items lists are hidden: main menu buttons, overshell entries,
// the song pause's Quit and Restart, and the gamepad chord to band3's pause
// menu (with PC Menu). Escape still opens the pause menu, the host's way in.
//
// Where each item's name comes from, read from the game's own scripts in its
// archive (tools/read_game_config.py --print) and Rock Band 3 Deluxe's patch
// archive (gen/patch_xbox.hdr, the same tool's Ark class):
// - the main menu's buttons: ui/main/main_hub.dta's SELECT_MSG, the shipped
//   game's and Deluxe's: mb_career.btn (Career), mb_trainers.btn (Training),
//   mb_musicstore.btn (Music Store as shipped; Deluxe makes it Play a Show,
//   dx_check_togo_play_a_show), mb_exit.btn (Quit, src/Hooks/quit_button.cpp)
// - the overshell's: ui/overshell/overshell_dir.dta's setup_options_list,
//   update_in_game_options and setup_game_options_list: overshell_game_options
//   (Options), overshell_restart, the quit tokens config/modes.dta's
//   pause_menu_quit_token gives (overshell_quit, _campaign, _tour,
//   _freestyle) and overshell_end_game (Skip Song and Quit, where songs can be
//   skipped); Deluxe's overshell_rb3esettings ("Deluxe Settings", its
//   dx_locale_updates.dta) in game_options.lst
// - band3's own: PC Menu, LAN Play, Turn Off Controller
//
// This is the part kept apart from the game, so it can be unit tested; the
// hooks are in src/Hooks/quit_button.cpp (the main menu),
// src/Hooks/head_to_head.cpp (Head to Head) and
// src/Hooks/overshell_pc_menu.cpp (the overshell's lists).

namespace band3::party {

struct Item {
    // in party_hidden_items
    std::string_view id;
    // the Party mode items page's row
    std::string_view label;
    // where it is, for the page's panel
    std::string_view where;
    // what hiding it does, for the page's panel
    std::string_view about;
    // in the default list
    bool by_default = false;
    // only Rock Band 3 Deluxe has it
    bool deluxe_only = false;
};

// every item, in the page's order
std::span<const Item> Items();
const Item* FindItem(std::string_view id);

// party_hidden_items' default: the by_default items' ids, ';'-separated
std::string DefaultList();
// the same, spelled out for the setting's definition (src/settings.cpp);
// the tests check it is DefaultList()
inline constexpr const char* kDefaultList =
    "career;training;play_a_show;music_store;options;quit;pc_menu;lan_play";

// The ids in a list, as party_hidden_items holds them: separated by ';',
// spaces around each trimmed, empty ones and repeats dropped. Unknown ids are
// kept (a newer band3's), and do nothing.
std::vector<std::string> SplitList(std::string_view list);
// back to text: the known ids in Items() order, then any others as they were
std::string JoinList(std::vector<std::string> ids);
bool InList(std::string_view list, std::string_view id);
// the list with the id in it if it wasn't, and out of it if it was
std::string ToggleItem(std::string_view list, std::string_view id);

// What party mode hides now: nothing while it's off. Built from the
// settings' values; the hooks make one where they act.
class Hidden {
public:
    Hidden() = default;
    Hidden(bool party_mode, std::string_view list);
    bool operator()(std::string_view id) const;
    bool Any() const { return !ids_.empty(); }

private:
    std::vector<std::string> ids_;
};

// The main menu ------------------------------------------------------------

// the top menu's buttons, top to bottom (mb_exit.btn is band3's or Deluxe's
// Quit, below the bottom one)
inline constexpr std::string_view kMainButtons[] = {
    "mb_playnow.btn", "mb_career.btn", "mb_trainers.btn",
    "mb_shop.btn",    "mb_musicstore.btn", "mb_exit.btn",
};

// The item a top menu button belongs to, or empty for one party mode never
// hides (Play Now, Customize). mb_musicstore.btn is the Music Store on the
// game as it shipped and Play a Show on Rock Band 3 Deluxe.
std::string_view MainButtonItem(std::string_view button, bool deluxe);

// The top menu's buttons party mode hides now, in kMainButtons' order
std::vector<std::string_view> HiddenMainButtons(const Hidden& hidden, bool deluxe);

// Where the focus goes from a hidden button: the next shown one below it, or
// above it when none is below; Play Now is never hidden. nullopt when the
// button isn't hidden (or isn't one of them): the focus stays.
std::optional<std::string_view> FocusAway(std::string_view focused,
                                          std::span<const std::string_view> hidden_buttons);

// The order the menu's up and down take, past the hidden buttons: the shown
// ones, top to bottom. The game's own navigation (PanelDir::PanelNav) steps
// through disabled buttons along the buttons' nav_down chain, so a hidden
// button, also disabled, is passed over without its neighbours' nav_up and
// nav_down changing; this is the order that gives, for the tests.
std::vector<std::string_view> NavOrder(std::span<const std::string_view> hidden_buttons);

// The script that hides them, run with main_hub_panel as $this: each hidden
// button that exists loses the focus to FocusAway's button, is disabled (so
// the navigation passes over it and it can't be selected) and hidden, and
// $band3_party_<button> remembers it; one remembered that isn't hidden any
// more is enabled and shown again on the top menu (MainHubState 1). Quit is
// hidden with its group too, mb_exit.grp, since Deluxe's poll shows the
// button again every frame. Then the gaps close: each shown button's group
// below Play Now (mb_<name>.grp, the button's transform parent) goes
// kMainRowHeight up its local z for each hidden button above it, from its z
// as first seen ($band3_party_z_<name>), so with none hidden every button is
// back where it was. The groups move, not the buttons: the menu's transition
// animations key the buttons' positions and restore them on every change of
// menu level. Nothing else of the menu is touched.
std::string MainMenuScript(std::span<const std::string_view> hidden_buttons);

// the top menu's row spacing, in z: the buttons sit about 29 apart (Play Now
// 72, Career 43, Training 14.3, Customize -14.8, Play a Show -43.3, Quit
// -72.8, as read from the running game on Rock Band 3 Deluxe)
inline constexpr int kMainRowHeight = 29;

// The overshell ------------------------------------------------------------

// band3's own entries' symbols (overshell_pc_menu.h, overshell_lan_play.h,
// overshell_power_off.cpp)
inline constexpr std::string_view kPcMenuEntry = "overshell_band3_pc_menu";
inline constexpr std::string_view kLanPlayEntry = "overshell_band3_lan_play";
inline constexpr std::string_view kPowerOffEntry = "band3_power_off_controller";

// The item an overshell list's entry belongs to, or empty for one party mode
// never takes out. `list` is the list's name: options.lst (a player's
// options, on a menu or in a song's pause) or game_options.lst (the Options
// it opens).
std::string_view EntryItem(std::string_view list, std::string_view entry);

// The entries party mode takes out of a list, as indices into it, last first
// (so each can be removed in turn)
std::vector<size_t> EntriesToRemove(std::string_view list, std::span<const std::string_view> entries,
                                    const Hidden& hidden);

// Whether the gamepad chord (both stick clicks, menu_shortcut.h) still opens
// band3's pause menu and the Instrument Lab: not while PC Menu is hidden
bool ChordAllowed(const Hidden& hidden);

}  // namespace band3::party
