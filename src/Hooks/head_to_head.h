#pragma once

#include <cstdint>
#include <string_view>

// Head to Head (head_to_head): Rock Band 1's Score Duel and Tug of War, two
// players on one part against each other. src/Hooks/head_to_head.cpp; design:
// docs/superpowers/specs/2026-11-18-head-to-head-design.md.

struct PPCContext;

namespace band3::head_to_head {

enum class Kind { kNone, kDuel, kTug };

// the game modes band3 adds, each with qp_coop as its parent mode, so
// GameMode::InMode("qp_coop") holds in them as in Quickplay
inline constexpr std::string_view kDuelMode = "h2h_duel";
inline constexpr std::string_view kTugMode = "h2h_tow";

// which head-to-head mode a game mode's name is
constexpr Kind KindOfMode(std::string_view mode) {
    if (mode == kDuelMode) return Kind::kDuel;
    if (mode == kTugMode) return Kind::kTug;
    return Kind::kNone;
}

// the game's current mode (GameMode's mMode) as head to head sees it
Kind Mode();

// in either head-to-head mode, where its rules hold: two players on one part,
// nobody fails, no band layer (band meter, band score, band overdrive), and
// nothing saved
inline bool Active() { return Mode() != Kind::kNone; }

// The lobby (OvershellSlot::IsValidControllerType, in duplicate_parts.cpp):
// true turns a joining player away, two being in the band already
bool BandFull(PPCContext& ctx, uint8_t* base);

// OvershellSlot::UpdateView, after the game's (overshell_power_off.cpp): a
// player's part list shows the parts they can't pick dimmed
void OnSlotUpdateView(PPCContext& ctx, uint8_t* base, uint32_t slot);

// MainHubPanel's hooks (src/Hooks/quit_button.cpp), which Quit shares: the
// play menu's Head to Head button and its mode screen.
// MainHubPanel::Enter, after the game's: makes them (the button only while
// the setting is on)
void OnMainHubEnter(PPCContext& ctx, uint8_t* base);
// MainHubPanel::UpdateStateView, after the game's: the button shows in the
// play menu (Play Now's choices) only
void OnMainHubState(PPCContext& ctx, uint8_t* base, uint32_t state);
// MainHubPanel::Handle's component_select of `component`: true when it was
// the Head to Head button, which opens the mode screen
bool OnMainHubSelect(PPCContext& ctx, uint8_t* base, const char* component);

// the label for a locale token the game has none for, or null
// (Locale::Localize's fallback, src/Hooks/modifiers.cpp)
const char* FallbackName(std::string_view token);

}  // namespace band3::head_to_head
