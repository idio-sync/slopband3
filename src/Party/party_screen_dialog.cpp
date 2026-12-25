#include "party_screen_dialog.h"
#include <imgui.h>
#include <chrono>
#include <optional>
#include <string>
#include "party.h"
#include "src/Launcher/launcher_style.h"
#include "src/Launcher/ui/party_board.h"
#include "src/Launcher/ui/theme.h"
#include "src/Net/song_pick_qr.h"
#include "src/Net/song_pick_qr_model.h"
#include "src/settings.h"

namespace band3::party_queue {

struct PartyScreenDialog::State {
    using Clock = std::chrono::steady_clock;
    std::string url;
    std::optional<song_pick_qr::Modules> code;
    std::optional<ImVec2> mouse;
    std::optional<Clock::time_point> moved;
};

PartyScreenDialog::PartyScreenDialog(rex::ui::ImGuiDrawer* imgui_drawer)
    : rex::ui::ImGuiDialog(imgui_drawer), state_(std::make_unique<State>()) {}

PartyScreenDialog::~PartyScreenDialog() = default;

void PartyScreenDialog::OnDraw(ImGuiIO& io) {
    if (hidden_ || io.DisplaySize.x < 1 || io.DisplaySize.y < 1) return;
    State& s = *state_;
    const auto now = State::Clock::now();
    if (ImGui::IsMousePosValid(&io.MousePos)) {
        if (s.mouse && (s.mouse->x != io.MousePos.x || s.mouse->y != io.MousePos.y)) s.moved = now;
        s.mouse = io.MousePos;
    }
    const auto info = Screen();
    if (!info) return;
    if (info->kind == ScreenKind::kBoard && s.moved &&
        std::chrono::duration<double>(now - *s.moved).count() < kStepAside) {
        return;
    }
    if (info->url != s.url) {
        s.url = info->url;
        s.code = s.url.empty() ? std::nullopt : song_pick_qr::Encode(s.url, song_pick_qr::kQuiet);
    }
    const song_pick_qr::Rect frame =
        song_pick_qr::CurrentGameFrame(uint32_t(io.DisplaySize.x), uint32_t(io.DisplaySize.y));
    // sized to the game's picture, which may not fill the window
    launcher::SetScale(frame.h / song_pick_qr::kFrameHeight);
    launcher::ui::SetLook(launcher::ui::LookFromSetting(REXCVAR_GET(launcher_style)));
    launcher::ui::DrawPartyScreen(ImGui::GetBackgroundDrawList(), io.DisplaySize, frame, *info,
                                  s.code ? &*s.code : nullptr);
}

}  // namespace band3::party_queue
