#pragma once

#include <optional>

#include "gamma_ramp.h"

// The display gamma ramp the game last handed the GPU, read from its
// D3D__SetRawGammaRamp call (Hooks/gamma_hook.cpp, raw_gamma.h), whichever
// graphics driver runs: under the SDK's emulated GPU, whose registers band3
// can't read on rexglue 0.11, it's the captures' ramp.

namespace band3::render {

// the hook, on the game's thread
void NoteGuestGamma(const GammaRamp& ramp);

// nullopt until the game has set one; any thread
std::optional<GammaRamp> GuestGamma();

}  // namespace band3::render
