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
// a highlighted banner's picture: its side, its room from the frame's left
// edge, and the gap to the text
constexpr float kIcon = 60;
constexpr float kIconLeft = 28;
constexpr float kIconGap = 16;

// its entrance (a fade and a drop from a little higher) and its exit (a fade,
// quicker: going needs no explaining)
constexpr float kEnterTime = 0.22f;
constexpr float kExitTime = 0.16f;
constexpr float kDrop = 10;
// a highlighted banner's picture settles from a little larger as the banner
// lands, and then the shine crosses it once
constexpr float kIconStart = 0.10f, kIconTime = 0.34f, kIconGrow = 0.22f;
constexpr float kShineStart = 0.30f, kShineTime = 0.65f;

constexpr float kPi = 3.14159265f;

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
// quick, then settling
float EaseOut(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

// how far in it is: 0 to 1 entering, 1 while up, 1 to 0 leaving
float Presence(const Banner& banner, bool motion) {
    if (!motion) return 1;
    return std::min(Clamp01(banner.age / kEnterTime), Clamp01(banner.left / kExitTime));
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

// a four-cornered shape, its corners' colours blended across it
void Quad(ImDrawList* dl, const ImVec2 (&p)[4], const ImU32 (&c)[4]) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6, 4);
    const auto i = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteIdx(i);
    dl->PrimWriteIdx(ImDrawIdx(i + 1));
    dl->PrimWriteIdx(ImDrawIdx(i + 2));
    dl->PrimWriteIdx(i);
    dl->PrimWriteIdx(ImDrawIdx(i + 2));
    dl->PrimWriteIdx(ImDrawIdx(i + 3));
    for (int k = 0; k < 4; ++k) dl->PrimWriteVtx(p[k], uv, c[k]);
}

// The shine: a slanted band of warm light crossing the frame once, left to
// right, `t` 0 to 1 across, inside `min`..`max`
void Shine(ImDrawList* dl, ImVec2 min, ImVec2 max, float t) {
    const float band = Px(44), slant = Px(30);
    const float travel = (max.x - min.x) + (band + slant) * 2;
    // smooth at both ends
    const float s = t * t * (3 - 2 * t);
    const float x = min.x - band + travel * s;
    const ImU32 clear = IM_COL32(255, 246, 200, 0), bright = IM_COL32(255, 246, 200, 58);
    dl->PushClipRect(min, max, true);
    Quad(dl, {{x - band, min.y}, {x, min.y}, {x - slant, max.y}, {x - band - slant, max.y}},
         {clear, bright, bright, clear});
    Quad(dl, {{x, min.y}, {x + band, min.y}, {x + band - slant, max.y}, {x - slant, max.y}},
         {bright, clear, clear, bright});
    dl->PopClipRect();
}

// RB3's gold star, for an achievement without a picture
void Star(ImDrawList* dl, ImVec2 centre, float radius, ImU32 col) {
    for (int i = 0; i < 10; ++i) {
        const float a = -kPi / 2 + float(i) * kPi / 5;
        const float r = i % 2 ? radius * 0.44f : radius;
        dl->PathLineTo(ImVec2(centre.x + std::cos(a) * r, centre.y + std::sin(a) * r));
    }
    dl->PathFillConcave(col);
}

// the picture (or the star) in its square, `scale` times its size about its centre
void DrawIcon(ImDrawList* dl, ImVec2 min, float side, float scale, rex::ui::ImmediateTexture* texture) {
    const ImVec2 c(min.x + side * 0.5f, min.y + side * 0.5f);
    const float half = side * 0.5f * scale;
    const ImVec2 a(c.x - half, c.y - half), b(c.x + half, c.y + half);
    const float rounding = Px(5);
    if (texture) {
        dl->AddImageRounded(Skin::Ref(texture), a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, rounding);
    } else {
        dl->AddRectFilled(a, b, SimpleLook() ? color::kFlatRow : IM_COL32(10, 16, 48, 255), rounding);
        Star(dl, ImVec2(c.x, c.y + half * 0.06f), half * 0.62f, color::kYellow);
    }
    dl->AddRect(a, b, IM_COL32(230, 220, 31, 110), rounding, 0, std::max(1.0f, std::round(Px(1))));
}

// as a sentence: the Rooms client's errors start lower case, as the log has them
std::string Sentence(std::string text) {
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') text[0] = char(text[0] - 'a' + 'A');
    return text;
}

}  // namespace

void DrawBanners(ImDrawList* dl, const ImGuiIO& io, std::span<const Banner> banners, const Skin& skin,
                 const BannerIcon& icon) {
    const TextStyle title = kCaps(text::kChip + 1);
    const TextStyle line = kPlain(text::kBody);
    // a highlighted banner's line is its subject (the achievement's name), a step up
    const TextStyle subject = kPlain(text::kBody + 2);
    const TextStyle detail = kPlain(text::kChip + 1);
    const float detail_line = text::kChip + 4;
    const bool motion = MotionOn(NowSeconds());
    float y = std::round(PageFor(io).At(0, kTop).y);
    for (const Banner& banner : banners) {
        const bool pictured = banner.highlight || !banner.icon.empty();
        const TextStyle& main = pictured ? subject : line;
        const std::string sentence = Sentence(banner.line);
        float text_w = std::max(TextWidth(title, banner.title), TextWidth(main, sentence));
        if (!banner.detail.empty()) text_w = std::max(text_w, TextWidth(detail, banner.detail));
        // the room left of the text: the picture's, or the side pad
        const float lead = pictured ? Px(kIconLeft + kIcon + kIconGap) : Px(kSidePad);
        const float w = std::round(std::clamp(text_w + lead + Px(kSidePad), Px(kMinWidth), Px(kMaxWidth)));
        const float wrap = w - lead - Px(kSidePad);
        const std::vector<std::string> lines = WrapText(main, sentence, wrap);
        const std::vector<std::string> details =
            banner.detail.empty() ? std::vector<std::string>{} : WrapText(detail, banner.detail, wrap);
        const float main_line = pictured ? Px(text::kBodyLine + 2) : Px(text::kBodyLine);
        float text_h = Px(text::kChip + 6) + main_line * float(lines.size());
        if (!details.empty()) text_h += Px(4) + Px(detail_line) * float(details.size());
        const float content_h = pictured ? std::max(text_h, Px(kIcon)) : text_h;
        const float h = Px(24) + content_h + Px(22);

        const float presence = Presence(banner, motion);
        const float top = std::round(y - Px(kDrop) * (1 - EaseOut(presence)));
        const float left = std::round((io.DisplaySize.x - w) * 0.5f);
        const ImVec2 min(left, top), max(left + w, top + h);
        const int first = dl->VtxBuffer.Size;
        DrawPanel(dl, min, max, skin);

        float tx = 0;
        float ty = top + Px(24) + (content_h - text_h) * 0.5f;
        if (pictured) {
            const float settle = motion ? EaseOut(Clamp01((banner.age - kIconStart) / kIconTime)) : 1;
            const int icon_first = dl->VtxBuffer.Size;
            rex::ui::ImmediateTexture* texture = icon && !banner.icon.empty() ? icon(banner.icon) : nullptr;
            DrawIcon(dl, ImVec2(std::round(left + Px(kIconLeft)), std::round(top + Px(24) + (content_h - Px(kIcon)) * 0.5f)),
                     std::round(Px(kIcon)), 1 + kIconGrow * (1 - settle), texture);
            FadeFrom(dl, icon_first, settle);
            tx = std::round(left + lead);
        }
        // centred without a picture, left beside one
        const auto x_for = [&](const TextStyle& style, std::string_view text) {
            return pictured ? tx : std::round(left + (w - TextWidth(style, text)) * 0.5f);
        };
        PaintText(dl, ImVec2(x_for(title, banner.title), std::round(ty)), title,
                  banner.highlight ? color::kYellow : color::kMuted, banner.title);
        ty += Px(text::kChip + 6);
        for (const std::string& text : lines) {
            PaintText(dl, ImVec2(x_for(main, text), std::round(ty)), main, banner.error ? color::kWarn : color::kText,
                      text);
            ty += main_line;
        }
        if (!details.empty()) ty += Px(4);
        for (const std::string& text : details) {
            PaintText(dl, ImVec2(x_for(detail, text), std::round(ty)), detail, color::kMuted, text);
            ty += Px(detail_line);
        }
        if (banner.highlight && motion) {
            const float t = (banner.age - kShineStart) / kShineTime;
            if (t > 0 && t < 1) {
                // inside the frame's border
                const float inset = SimpleLook() ? Px(5) : Px(10);
                Shine(dl, ImVec2(min.x + inset, min.y + inset), ImVec2(max.x - inset, max.y - inset), t);
            }
        }
        FadeFrom(dl, first, presence);
        // the ones under it close up as it leaves
        y += (h + Px(kGap)) * std::min(1.0f, presence * 2);
    }
}

}
