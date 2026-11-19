#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

// PC Menu: an entry in each player's overshell options (Start in a menu, and
// the song's pause options) that opens band3's pause menu, the one way to it
// from an instrument (the stick-click chord leaves instruments out, since
// their solo frets and pads send stick clicks).
//
// The game's script builds the list, RB3's and Rock Band 3 Deluxe's alike
// (setup_options_list and update_in_game_options in
// ui/overshell/overshell_dir.dta), and hands it to the list with
// {options.lst set_data $options}; src/Hooks/overshell_pc_menu.cpp adds PC
// Menu there and answers its pick before the script's SELECT_MSG sees it, so
// neither script needs to know it.
//
// This is the part kept apart from the game, so it can be unit tested.

namespace band3::overshell {

// the entry's symbol, and what the locale has for it (Locale::Localize's
// fallback, src/Hooks/modifiers.cpp)
inline constexpr std::string_view kPcMenu = "overshell_band3_pc_menu";
inline constexpr const char* kPcMenuLabel = "PC Menu";

// the list PC Menu goes in: its name
inline constexpr std::string_view kOptionsList = "options.lst";

// Whether a list given entries (a symbol each, empty for anything else) is a
// player's overshell options: options.lst, with one of the overshell's own
// entries (overshell_..., not band3's own overshell_band3_...), since other
// screens may name a list options.lst too.
bool IsOvershellOptions(std::string_view list_name, std::span<const std::string_view> entries);

// Where PC Menu goes in the entries: above Leave (overshell_leave), or last
// where there's no Leave (practice); none when it's there already.
std::optional<size_t> PcMenuIndex(std::span<const std::string_view> entries);

// the label for a locale token the game has none for, or null
const char* FallbackName(std::string_view token);

// PC Menu picked: the hook (the game thread) asks, and the in-game dialog
// (the UI thread) takes the request each frame, which clears it
void RequestPcMenu();
bool PcMenuRequested();

}  // namespace band3::overshell
