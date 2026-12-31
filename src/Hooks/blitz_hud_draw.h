#pragma once

#include <array>
#include <imgui.h>
#include "src/Hooks/blitz.h"
#include "src/Launcher/ui/skin.h"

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

// The same with the parts side by side (blitz_road): a ladder of multipliers,
// each part's icon on the row in `rows` (from the top; between two while it
// climbs) with how far it is to the next around it.
void DrawLadder(ImDrawList* dl, ImVec2 at, float scale, const Snapshot& s, const Ladder& ladder,
                const std::array<float, kParts>& rows, const HudGlow& glow, const launcher::ui::Skin& skin);
// each part's icon at the near end of its road, but for the one being played
void DrawRoadIcons(ImDrawList* dl, ImVec2 picture, float scale, const Snapshot& s, const launcher::ui::Skin& skin);
constexpr float kLadderWidth = 216;
constexpr float kLadderHeight = 250;

}  // namespace band3::blitz
