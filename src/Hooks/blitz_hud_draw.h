#pragma once

#include <imgui.h>
#include "src/Hooks/blitz.h"

// Blitz's overlay as it's drawn (blitz_hud.cpp decides when and where).

namespace band3::blitz {

// how lately something came, 1 just now to 0 long enough ago
struct HudGlow {
    float checkpoint = 0;
    float bonus = 0;
};

// with its top left at `at`, `scale` pixels to one of the game's 1280x720
void DrawHud(ImDrawList* dl, ImVec2 at, float scale, const Snapshot& s, const HudGlow& glow);

// its size, of the game's 1280x720
constexpr float kHudWidth = 232;
constexpr float kHudHeight = 236;

}  // namespace band3::blitz
