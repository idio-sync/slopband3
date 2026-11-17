#pragma once
#include <functional>
#include <span>
#include <string_view>
#include <imgui.h>
#include <rex/ui/immediate_drawer.h>
#include "online_model.h"
#include "skin.h"

// The banners as drawn (online_model.h has which and when): slim
// pause-container frames at the top centre, as wide as their text, over the
// game without darkening it: a caps title over a line, an error's line in
// the warning colour. Each drops in and fades, and fades out a little quicker.
//
// A highlighted banner (an achievement) is the one moment that earns more:
// its picture (or, without one, a gold star, as RB3 scores a song) left of
// its text, settling in as the banner lands, and a single shine across the
// frame, as a gold star's catches the light. Nothing moves with Windows'
// animations off (motion.h). Drawing only: they take no input.

namespace band3::launcher::ui {

// the picture for a banner's icon key (Banner::icon), or null while there's
// none or it hasn't loaded; on the UI thread, as the banners draw
using BannerIcon = std::function<rex::ui::ImmediateTexture*(std::string_view key)>;

void DrawBanners(ImDrawList* dl, const ImGuiIO& io, std::span<const Banner> banners, const Skin& skin,
                 const BannerIcon& icon = {});

}
