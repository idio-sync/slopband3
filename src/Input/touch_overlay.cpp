#include "touch_overlay.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <string_view>
#include "src/Input/touch_driver.h"
#include "src/Input/touch_play.h"
#include "src/Launcher/launcher_style.h"
#include "src/Launcher/ui/theme.h"

namespace band3::input {

namespace {

namespace ui = band3::launcher::ui;

struct Rgb {
    int r, g, b;
    ImU32 At(int alpha) const { return IM_COL32(r, g, b, alpha); }
};

// the lanes' colours, as the game's gems
constexpr Rgb kGreen{60, 200, 70}, kRed{225, 50, 45}, kYellow{240, 205, 50}, kBlue{50, 120, 235},
    kOrange{240, 140, 40};
constexpr std::array<Rgb, 5> kFretColours{kGreen, kRed, kYellow, kBlue, kOrange};
// red, yellow, blue, green and the kick
constexpr std::array<Rgb, 5> kDrumColours{kRed, kYellow, kBlue, kGreen, kOrange};

ImVec2 V(touch::Point p) { return {p.x, p.y}; }

void DrawLane(ImDrawList* dl, const touch::View& view, int lane, float w, float h, float line) {
    const bool lit = (view.lit_lanes >> lane & 1u) != 0;
    if (!lit && !view.guides) return;
    const Rgb colour = (view.kind == InstrumentKind::kDrums ? kDrumColours : kFretColours)[size_t(lane)];
    const auto q = touch::LaneTarget(view.kind, view.layout, lane, w, h);
    const ImVec2 a = V(q[0]), b = V(q[1]), c = V(q[2]), d = V(q[3]);
    if (view.layout == touch::Layout::kWide || lit) {
        dl->AddQuadFilled(a, b, c, d, colour.At(lit ? 120 : 28));
    }
    dl->AddQuad(a, b, c, d, colour.At(lit ? 255 : 110), lit ? line * 2 : line);
}

void DrawButton(ImDrawList* dl, const touch::Box& box, std::string_view label, float scale) {
    const ImVec2 min{box.x0, box.y0}, max{box.x1, box.y1};
    const float round = 10 * scale;
    dl->AddRectFilled(min, max, IM_COL32(10, 12, 20, 130), round);
    dl->AddRect(min, max, IM_COL32(255, 255, 255, 90), round, 0, std::max(1.0f, 1.5f * scale));
    // smaller where the word is long
    float size = 17;
    const float room = (box.x1 - box.x0) - 10 * scale;
    if (const float width = ui::TextWidth(ui::kCaps(size), label); width > room) size *= room / width;
    const ui::TextStyle style = ui::kCaps(size);
    const float width = ui::TextWidth(style, label);
    const touch::Point at = box.Centre();
    ui::PaintText(dl, {at.x - width / 2, at.y - size * scale / 2}, style, IM_COL32(255, 255, 255, 215), label);
}

}

void TouchOverlayDialog::OnDraw(ImGuiIO& io) {
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w < 1 || h < 1) return;
    const touch::View view = touch::UpdateView(w, h);
    if (!view.shown) return;
    band3::launcher::SetScale(band3::launcher::ScaleFor(io.DisplaySize));
    const float scale = touch::FrameIn(w, h).scale;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("band3##touch", nullptr, kFlags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (view.playing) {
            const int lanes = touch::LaneCount(view.kind) + (view.kind == InstrumentKind::kDrums ? 1 : 0);
            for (int l = 0; l < lanes; l++) {
                DrawLane(dl, view, l, w, h, std::max(1.0f, 1.5f * scale));
            }
        }
        for (const touch::PlacedButton& b : touch::Buttons(view.kind, view.playing, w, h)) {
            // the instrument's button names the one it is now
            DrawButton(dl, b.box,
                       b.button == touch::Button::kInstrument ? InstrumentKindLabel(view.kind)
                                                              : touch::ButtonLabel(b.button),
                       scale);
        }
    }
    ImGui::End();
}

}
