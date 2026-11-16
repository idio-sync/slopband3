#pragma once
#include <span>
#include <imgui.h>
#include "online_model.h"
#include "skin.h"

// Online play's banners as drawn (online_model.h has which and when): slim
// pause-container frames at the top centre, over the game without darkening
// it, a caps title over one line, an error's line in the warning colour.
// Drawing only: they take no input.

namespace band3::launcher::ui {

void DrawBanners(ImDrawList* dl, const ImGuiIO& io, std::span<const Banner> banners, const Skin& skin);

}
