#pragma once
#include <imgui.h>
#include "fps_counter_model.h"

// The FPS counter as drawn (fps_counter_model.h has what it says): a small
// box in a corner of the window, in the menus' type and colours, over the
// game without darkening it. Simple is the game's rate, large, coloured
// against its target; Detailed adds the frame time, the target, the window's
// rate and the wait to the screen, as a table. Drawing only: it takes no input.
// The page's scale and look are set first (launcher_style.h's SetScale, theme.h's SetLook).

namespace band3::launcher::ui {

void DrawFpsCounter(ImDrawList* dl, const ImGuiIO& io, const FpsReading& reading,
                    FpsCounterStyle style, ScreenCorner corner);

}  // namespace band3::launcher::ui
