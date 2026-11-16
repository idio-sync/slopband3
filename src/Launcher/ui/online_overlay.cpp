#include "online_overlay.h"
#include <cmath>
#include "src/Launcher/launcher_style.h"
#include "screen_kit.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// at 1280x720: wide enough for a Rooms error on two lines
constexpr float kWidth = 560;
constexpr float kTop = 18;
constexpr float kGap = 8;

}  // namespace

void DrawBanners(ImDrawList* dl, const ImGuiIO& io, std::span<const Banner> banners, const Skin& skin) {
    const TextStyle title = kCaps(text::kChip + 1);
    const TextStyle line = kPlain(text::kBody);
    const float w = Px(kWidth);
    const float left = std::round((io.DisplaySize.x - w) * 0.5f);
    float y = std::round(PageFor(io).At(0, kTop).y);
    for (const Banner& banner : banners) {
        // as a sentence: the Rooms client's errors start lower case, as the log has them
        std::string sentence = banner.line;
        if (!sentence.empty() && sentence[0] >= 'a' && sentence[0] <= 'z') sentence[0] = char(sentence[0] - 'a' + 'A');
        const std::vector<std::string> lines = WrapText(line, sentence, w - Px(64));
        const float h = Px(26) + Px(text::kChip + 6) + Px(text::kBodyLine) * float(lines.size()) + Px(22);
        const ImVec2 min(left, y), max(left + w, y + h);
        DrawPanel(dl, min, max, skin);
        float ty = y + Px(24);
        const float cx = left + w * 0.5f;
        PaintText(dl, ImVec2(cx - TextWidth(title, banner.title) * 0.5f, ty), title, color::kMuted, banner.title);
        ty += Px(text::kChip + 6);
        for (const std::string& text : lines) {
            PaintText(dl, ImVec2(cx - TextWidth(line, text) * 0.5f, ty), line,
                      banner.error ? color::kWarn : color::kText, text);
            ty += Px(text::kBodyLine);
        }
        y += h + Px(kGap);
    }
}

}
