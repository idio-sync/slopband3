#pragma once
#include <string>
#include "src/Game/calibration_presets.h"

struct PPCContext;

// The game's side of the calibration presets (src/Game/calibration_presets.h):
// what its calibration is now, and setting another. The game's memory is read
// and written on the game thread only; the UI thread gets a copy and leaves a
// request.

namespace band3::calibration {

// Each frame, on the game thread (frame_counter.cpp's App::DrawRegular).
void RunFrame(PPCContext& ctx, uint8_t* base);

// Any thread: the game as of its last frame, and the preset waiting.
Game Status();
// Any thread: sets the game to `lag` (against the console's latencies), the
// preset `name`'s, as soon as HoldFor allows: at once in the menus, after the
// song during one. Takes the place of one still waiting.
void Request(const std::string& name, const Lag& lag);
void Cancel();
// the preset waiting goes by another name now
void RenameRequest(const std::string& from, const std::string& to);

}  // namespace band3::calibration
