#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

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
// true for an empty overshell slot (OvershellSlot*) while two are in the band
// already, turning a third player away; the two players' own slots stay open
bool SlotClosed(PPCContext& ctx, uint8_t* base, uint32_t slot);

// OvershellSlot::UpdateView, after the game's (overshell_power_off.cpp): a
// player's part list shows the parts they can't pick dimmed
void OnSlotUpdateView(PPCContext& ctx, uint8_t* base, uint32_t slot);

// whether Rock Band 3 Deluxe's part lists are the ones shown. On the game thread.
bool DeluxeLists(PPCContext& ctx, uint8_t* base);

// the mode's name in score history: score_duel, tug_of_war ("" for none)
const char* ModeName(Kind kind);

// MetaPerformer::IsNoFailActive as the game has it, without head to head's
// no-fail: the band's No Fail modifier is on (score history's no_fail)
bool BandNoFail(PPCContext& ctx, uint8_t* base, uint32_t meta_performer);

// How a player came out of a duel
enum class Result { kWon, kLost, kDraw };
const char* ResultName(Result result);

// a player in the song, as head to head ranks them
struct Standing {
    uint32_t player = 0;  // Player*
    int slot = 0;         // the band's player slot, from 0
    int hits = 0;         // notes hit so far
    int notes = 0;        // notes hit and missed so far: the whole chart by the end
    int score = 0;
    bool failed = false;  // dropped out (Player's enabled state), as no-fail prevents
    int turns_of = -1;    // in a Tug of War, whose turns they play: 0 the first's, 1 the second's
    Result result = Result::kDraw;
    // notes hit so far, 0-100
    double Accuracy() const { return notes ? 100.0 * hits / notes : 0.0; }
};

// the song's players other than singers, in slot order, each with their
// result: in a Score Duel by its rule (the higher accuracy, then the higher
// score; level on both is a draw), in a Tug of War the way the meter leans
// (dead centre is a draw); empty outside a song. On the game thread.
std::vector<Standing> Standings(PPCContext& ctx, uint8_t* base);

// App::DrawRegular, each frame (frame_counter.cpp): during a Score Duel, each
// player's accuracy and score by their highway, and the band score hidden
void RunFrame(PPCContext& ctx, uint8_t* base);

// Game's constructor and destructor (rb3e_events.cpp): a song starts, ends
// (the readouts are hidden then, for the next song)
void OnSongStart();
void OnSongEnd(PPCContext& ctx, uint8_t* base);

// The gauge (head_to_head_gauge.h; RunFrame hands its snapshot over). From
// UILabel::DrawShowing (mouse_hover.cpp), after the game's, on the game
// thread: whether `label` (a label's Hmx::Object, the address scripts hand
// out, not its UILabel*) is one the gauge places itself by (the mark at the
// rope's place, a player's readout), and then where its text was drawn on the
// game's picture, 0..1 across and down
bool GaugeWatches(uint32_t label);
void OnGaugeLabelDrawn(uint32_t label, float u0, float v0, float u1, float v1);

// MainHubPanel's hooks (src/Hooks/quit_button.cpp), which Quit shares: the
// play menu's Head to Head button and its mode screen.
// MainHubPanel::UpdateStateView, before the game's: makes the button and
// attaches its PropAnim transition tracks while the setting is on (with it off
// the menu is the game's own), so the state's trigger animates it alongside
// Quickplay and Tour.
void OnMainHubBeforeState(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t old_state);
// MainHubPanel::Handle's component_select of `component`: true when it was
// the Head to Head button, which opens the mode screen
bool OnMainHubSelect(PPCContext& ctx, uint8_t* base, const char* component);

// the label for a locale token the game has none for, or null
// (Locale::Localize's fallback, src/Hooks/modifiers.cpp)
const char* FallbackName(std::string_view token);

// Tug of War's turns (shared parts' hooks, duplicate_parts.cpp) ---------------

// In a Tug of War the players take turns, each on a chart of their own turns'
// notes: the part's stem follows the turn's player alone (the other, with no
// notes to miss, doesn't keep it up through their misses), and two players on
// one difficulty have base scores (star thresholds) of their own
bool TakingTurns();

}  // namespace band3::head_to_head
