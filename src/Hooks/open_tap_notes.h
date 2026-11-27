#pragma once

#include <cstdint>

struct PPCContext;

// Open notes and tap notes on PART GUITAR and PART BASS (open_and_tap_notes;
// src/Hooks/open_tap_notes.cpp, the rules in open_tap_model.h). The game
// functions src/Hooks/modifiers.cpp hooks too call in here, as a function has
// one hook.

namespace band3::open_tap_notes {

// SongParser::PitchToSlot(parser, pitch, int* difficulty, tick), after the
// game's: on a track with [ENHANCED_OPENS], an open note's pitch (95, 83, 71)
// is its difficulty's green. Sets ctx.r3 and *difficulty when it is.
void AfterPitchToSlot(PPCContext& ctx, uint8_t* base, uint32_t parser, int32_t pitch,
                      uint32_t difficulty);

// GameGemList::AddGameGem(list, GameGem* gem, NoStrumState), before the
// game's: marks a gem open or tap, takes an open note out of a chord, and
// makes a tap a HOPO (ctx.r5).
void BeforeAddGameGem(PPCContext& ctx, uint8_t* base);

// GameGemList::WillBeNoStrum(list, const GameGem* gem): false when the
// game's own rule applies; otherwise true, with the answer in no_strum (a gem
// next to an open note).
bool WillBeNoStrum(uint8_t* base, uint32_t list, uint32_t gem, bool& no_strum);

}  // namespace band3::open_tap_notes
