#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Rock Band 3 Deluxe's settings that band3's own settings take the place of,
// taken out of Deluxe's settings menu so there's one of each:
//
// - Venue FPS (Venue > Graphics)          band3's Venue frame rate (background_fps)
// - FPS counter (Venue > Graphics)        band3's FPS counter (debug_overlay)
// - Controller Input Offsets (Advanced)   band3's Delay per controller type (joypad_lag)
// - Intro movie (Advanced > Functional)   band3's Intro movie (intro_movie)
// - Song speed (Set Speeds)               band3's Song speed (song_speed)
//
// Deluxe builds each page of its menu from a list in its config
// ({find $syscfg dx_settings <page> view}, its dx_state in
// _ark/dx/overshell/dx_overshell_funcs.dta, as of r1772): an entry is a
// symbol, or a command that gives one ({if_else $dx_60fps os_venuefps_on
// os_venuefps_off}). The entry that can give one of a setting's symbols comes
// out of the list. Four of the pages answer a pick by its symbol, so nothing
// else changes; Set Speeds answers by the row's position (selected_data 0, 1,
// 2), so with Song speed (row 1) gone its tests for row 2 (Acceleration
// mode) test row 1 instead.
//
// Deluxe still reads the values it saved, so band3 sets them after it has
// (DeluxeScript), and on the first start with this, takes the ones a player
// changed into its own settings (Carry).
//
// This is the part kept apart from the game, so it can be unit tested;
// src/Hooks/deluxe_settings.cpp does it in the game.

namespace band3::deluxe_settings {

// a page's entries to take out: those mentioning any of the symbols
struct Hidden {
    std::string_view page;
    std::vector<std::string_view> symbols;
};
std::span<const Hidden> HiddenEntries();

// Set Speeds, whose rows go by position
inline constexpr std::string_view kSpeedsPage = "dxState_SetSpeeds";

// A config node, as read from the game: an int, a symbol, or an array (a
// command or a property too) of nodes. Anything else is kOther.
struct Node {
    enum class Kind { kInt, kSymbol, kArray, kOther };
    Kind kind = Kind::kOther;
    int value = 0;
    std::string symbol;
    std::vector<Node> nodes;

    static Node Int(int v) { return {.kind = Kind::kInt, .value = v}; }
    static Node Sym(std::string s) { return {.kind = Kind::kSymbol, .symbol = std::move(s)}; }
    static Node Array(std::vector<Node> n) { return {.kind = Kind::kArray, .nodes = std::move(n)}; }
};

// whether the node is, or holds anywhere in it, one of the symbols
bool Mentions(const Node& node, std::span<const std::string_view> symbols);

// The entries of a page's view (its array: `view` first, then the entries)
// to take out, by index into the array, last first, so each removal leaves
// the next index right
std::vector<size_t> Removals(const Node& view, std::span<const std::string_view> symbols);

// Where Set Speeds' button handlers test for row 2 ({== {$current_list
// selected_data} 2}, and !=): the path of indices from the button array to
// each test's 2, which becomes 1 once Song speed (row 1) is out
std::vector<std::vector<size_t>> SpeedRowTests(const Node& button);

// What Deluxe had saved, read as the game started, for Carry
struct DeluxeValues {
    // $emulatefps: 30, or 60 with Venue FPS on
    std::optional<int> venue_fps;
    // $dx_fps_counter
    std::optional<bool> fps_counter;
    // $dx_current_intro_movie: deluxe, vanilla, disabled
    std::string intro;
    // Controller Input Offsets: each controller type whose game lag a script
    // moved off the game's own, and to what (ms)
    std::vector<std::pair<uint32_t, float>> lags;
};

// band3's settings Carry reads
struct Band3Values {
    int background_fps = 0;
    bool debug_overlay = false;
    std::string intro_movie;
    std::string joypad_lag;
};

// one setting for Carry to change: name and value, as band3.toml has it
struct Change {
    std::string cvar;
    std::string value;
};

// joypad_lag's own helpers (launcher::LagFor and WithLag): one type's game
// lag in a joypad_lag value, and the value with it set
struct LagText {
    std::function<std::optional<float>(std::string_view text, uint32_t type)> lag_for;
    std::function<std::string(std::string_view text, uint32_t type, float ms)> with_lag;
};

// The settings to change so band3's say what Deluxe's did, where the player
// had changed Deluxe's and left band3's as they were: Venue FPS on gives a
// venue frame rate of 60, its FPS counter band3's, its intro Rock Band 3's or
// none, its offsets joypad_lag entries for the controller types joypad_lag
// doesn't set.
std::vector<Change> Carry(const DeluxeValues& deluxe, const Band3Values& band3, const LagText& lag);

// band3's intro_movie as Deluxe's $dx_current_intro_movie: none is disabled,
// rb3 vanilla, the rest (the game's, and the old games', whose file band3
// plays in place of Deluxe's) deluxe
std::string_view IntroFor(std::string_view intro_movie);

// The script that sets Deluxe's values to band3's, run each start once Deluxe
// has read its own: its venue rate the venues' 30 (band3's Venue frame rate
// sets the rest), its FPS counter off, its intro band3's. Does nothing without
// Deluxe.
std::string DeluxeScript(std::string_view intro_movie);

}  // namespace band3::deluxe_settings
