#include "src/Hooks/blitz_hud.h"
#include "src/sdk_compat/cvar.h"
#include <algorithm>
#include <utility>
#include "src/Hooks/aspect_model.h"
#include "src/Hooks/blitz_hud_draw.h"
#include "src/Hooks/head_to_head_gauge.h"
#include "src/Input/song_state.h"
#include "src/Launcher/launcher_style.h"
#include "src/Render/renderer_switch.h"
#include "src/settings.h"

namespace band3::blitz {

namespace {
// where it goes in the game's 1280x720 picture, between the crowd meter and the highway
constexpr float kLeft = 124, kTop = 268;
// how long a checkpoint and a bonus show, in seconds
constexpr double kCheckpointShows = 1.5, kBonusShows = 1.2;

// 1 as it came at `at`, down to 0 `shows` seconds on
float Fading(double now, double at, double shows) {
    return static_cast<float>(std::clamp(1 - (now - at) / shows, 0.0, 1.0));
}
}  // namespace

HudDialog::HudDialog(rex::ui::ImGuiDrawer* imgui_drawer, std::function<bool()> covered)
    : ImGuiDialog(imgui_drawer), covered_(std::move(covered)) {}

void HudDialog::OnDraw(ImGuiIO& io) {
    if (hidden_ || (covered_ && covered_()) || !input::SongBeingPlayed()) return;
    if (io.DisplaySize.x < 1 || io.DisplaySize.y < 1) return;
    const Snapshot s = Now();
    if (!s.show) return;
    const double now = ImGui::GetTime();
    // a song starting over counts from 0 again, which isn't a new one
    if (std::exchange(checkpoints_, s.checkpoints) < s.checkpoints) checkpoint_at_ = now;
    if (std::exchange(bonuses_, s.bonuses) < s.bonuses) bonus_at_ = now;

    // the game's picture in the window, as Head to Head's gauge finds it
    namespace gauge = head_to_head::gauge;
    const bool fill = render::ShowsNativePicture() && REXCVAR_GET(native_fill_window);
    const bool letterbox =
        !rex::cvar::GetFlagInfo("present_letterbox") || rex::cvar::Query<bool>("present_letterbox");
    const gauge::Picture picture = gauge::PictureInWindow(
        static_cast<uint32_t>(io.DisplaySize.x), static_cast<uint32_t>(io.DisplaySize.y), fill, letterbox);
    const float scale = gauge::FrameScale(picture, {});
    if (scale <= 0) return;
    // the launcher's type is drawn at its page's scale, which each screen sets
    launcher::SetScale(scale);
    // measured from the picture's middle, where the highway is, so it stays
    // beside it in a wider one
    const ImVec2 at(std::max(picture.x + picture.w / 2 - (gauge::kFrameWidth / 2 - kLeft) * scale, 0.0f),
                    picture.y + picture.h / 2 - (gauge::kFrameHeight / 2 - kTop) * scale);
    DrawHud(ImGui::GetBackgroundDrawList(), at, scale, s,
            {.checkpoint = Fading(now, checkpoint_at_, kCheckpointShows),
             .bonus = Fading(now, bonus_at_, kBonusShows)});
}

}  // namespace band3::blitz
