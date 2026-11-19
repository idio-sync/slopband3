#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

// LAN Play in the overshell: an entry in each player's overshell options, right
// below Play Online (or below Online Options, which takes its place once the
// game is online), that takes the game online if it isn't and opens band3's
// Rooms menu on its LAN GAMES list (src/Launcher/ui/rooms_screen.h). There
// only while LAN Play runs (liveless on), and only where the overshell offers
// online play at all, so not in practice or a song's options.
//
// As PC Menu (overshell_pc_menu.h), src/Hooks/overshell_pc_menu.cpp adds it as
// the script hands the options to options.lst and answers its pick before the
// script's SELECT_MSG sees it, so neither RB3's script nor Rock Band 3 Deluxe's
// needs to know it.
//
// This is the part kept apart from the game, so it can be unit tested.

namespace band3::overshell_lan_play {

// the entry's symbol, and what the locale has for it (Locale::Localize's
// fallback, src/Hooks/modifiers.cpp)
inline constexpr std::string_view kLanPlay = "overshell_band3_lan_play";
inline constexpr const char* kLanPlayLabel = "LAN Play";

// Where LAN Play goes in a player's overshell options (a symbol each, empty
// for anything else): right below Play Online or Online Options, by any of
// the tokens Deluxe picks between (src/Game/pc_text.h). None while LAN Play
// isn't running (`lan_running`), where neither entry is, or when it's there
// already.
std::optional<size_t> LanPlayIndex(std::span<const std::string_view> entries, bool lan_running);

// the label for a locale token the game has none for, or null
const char* FallbackName(std::string_view token);

// LAN Play picked: the hook (the game thread) asks, and the in-game dialog
// (the UI thread) takes the request each frame, which clears it
void RequestLanPlay();
bool LanPlayRequested();

}  // namespace band3::overshell_lan_play
