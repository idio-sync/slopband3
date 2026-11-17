#include "online_overlay.h"
#include <algorithm>
#include <cmath>
#include "src/Launcher/launcher_style.h"
#include "motion.h"
#include "screen_kit.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// at 1280x720: as wide as its text, from a short note's to a Rooms error's on
// two lines
constexpr float kMinWidth = 320;
constexpr float kMaxWidth = 560;
// the text's room inside the frame, each side
constexpr float kSidePad = 32;
constexpr float kTop = 18;
constexpr float kGap = 8;
// its entrance (a fade and a drop from a little higher) and its exit (a fade)
constexpr float kEnterTime = 0.18f;
constexpr float kExitTime = 0.30f;
constexpr float kDrop = 10;

// how far in it is: 0 to 1 entering, 1 while up, 1 to 0 leaving
float Presence(const Banner& banner, bool motion) {
    if (!motion) return 1;
    const float in = std::clamp(banner.age / kEnterTime, 0.0f, 1.0f);
    const float out = std::clamp(banner.left / kExitTime, 0.0f, 1.0f);
    return std::min(in, out);
}

// every vertex drawn since `first` this much more transparent
void FadeFrom(ImDrawList* dl, int first, float alpha) {
    if (alpha >= 1) return;
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImU32& col = dl->VtxBuffer[i].col;
        const auto a = static_cast<unsigned>(std::lround(float((col >> IM_COL32_A_SHIFT) & 0xFF) * alpha));
        col = (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
    }
}

}  // namespace

void DrawBanners(ImDrawList* dl, const ImGuiIO& io, std::span<const Banner> banners, const Skin& skin) {
    const TextStyle title = kCaps(text::kChip + 1);
    const TextStyle line = kPlain(text::kBody);
    const bool motion = MotionOn(NowSeconds());
    float y = std::round(PageFor(io).At(0, kTop).y);
    for (const Banner& banner : banners) {
        // as a sentence: the Rooms client's errors start lower case, as the log has them
        std::string sentence = banner.line;
        if (!sentence.empty() && sentence[0] >= 'a' && sentence[0] <= 'z') sentence[0] = char(sentence[0] - 'a' + 'A');
        const float text_w = std::max(TextWidth(title, banner.title), TextWidth(line, sentence));
        const float w = std::round(std::clamp(text_w + Px(kSidePad) * 2, Px(kMinWidth), Px(kMaxWidth)));
        const std::vector<std::string> lines = WrapText(line, sentence, w - Px(kSidePad) * 2);
        const float h = Px(26) + Px(text::kChip + 6) + Px(text::kBodyLine) * float(lines.size()) + Px(22);
        const float presence = Presence(banner, motion);
        // eased in: quick, then settling
        const float eased = 1 - (1 - presence) * (1 - presence);
        const float top = std::round(y - Px(kDrop) * (1 - eased));
        const float left = std::round((io.DisplaySize.x - w) * 0.5f);
        const int first = dl->VtxBuffer.Size;
        DrawPanel(dl, ImVec2(left, top), ImVec2(left + w, top + h), skin);
        float ty = top + Px(24);
        const float cx = left + w * 0.5f;
        PaintText(dl, ImVec2(std::round(cx - TextWidth(title, banner.title) * 0.5f), ty), title,
                  banner.highlight ? color::kYellow : color::kMuted, banner.title);
        ty += Px(text::kChip + 6);
        for (const std::string& text : lines) {
            PaintText(dl, ImVec2(std::round(cx - TextWidth(line, text) * 0.5f), ty), line,
                      banner.error ? color::kWarn : color::kText, text);
            ty += Px(text::kBodyLine);
        }
        FadeFrom(dl, first, presence);
        // the ones under it close up as it leaves
        y += (h + Px(kGap)) * std::min(1.0f, presence * 2);
    }
}

}
