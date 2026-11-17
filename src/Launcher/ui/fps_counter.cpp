#include "fps_counter.h"
#include <algorithm>
#include <cmath>
#include "src/Launcher/launcher_style.h"
#include "theme.h"

namespace band3::launcher::ui {

namespace {

// at 1280x720
constexpr float kMargin = 12;
constexpr float kRounding = 5;
// Simple: the number, and FPS after it
constexpr float kNumberSize = 28;
constexpr float kUnitSize = text::kKey;
constexpr float kSimplePadX = 12;
constexpr float kSimplePadY = 6;
constexpr float kUnitGap = 6;
// Detailed: caps labels, then the values, right-aligned
constexpr float kLabelSize = text::kKey;
constexpr float kValueSize = 19;
constexpr float kRowHeight = 23;
constexpr float kDetailPadX = 14;
constexpr float kDetailPadY = 9;
constexpr float kColumnGap = 18;
// before a group of lines (the computer's): room, with a hairline in it
constexpr float kGroupGap = 9;

ImU32 HealthColor(FpsHealth health) {
    switch (health) {
        case FpsHealth::kShort: return color::kWarn;
        case FpsHealth::kWellShort: return color::kBad;
        case FpsHealth::kHolding: break;
    }
    return color::kText;
}

ImVec2 Place(const ImGuiIO& io, ScreenCorner corner, ImVec2 size) {
    const BoxOrigin o = CornerBoxOrigin(corner, io.DisplaySize.x, io.DisplaySize.y, size.x, size.y, Px(kMargin));
    return ImVec2(std::round(o.x), std::round(o.y));
}

// the box: the menus' dark panel, translucent over the game; Simple's solid
void DrawBox(ImDrawList* dl, ImVec2 min, ImVec2 max) {
    const bool simple = SimpleLook();
    dl->AddRectFilled(min, max, simple ? color::kFlatPanel : color::kPanelFill, Px(kRounding));
    dl->AddRect(min, max, simple ? color::kFlatPanelEdge : color::kTealEdge, Px(kRounding), 0,
                std::max(1.0f, std::round(Px(1))));
}

void DrawSimple(ImDrawList* dl, const ImGuiIO& io, const FpsReading& reading, ScreenCorner corner) {
    const TextStyle number = kCaps(kNumberSize);
    const TextStyle unit = kCaps(kUnitSize);
    const std::string shown = SimpleFpsText(reading.game_fps);
    // as wide as three digits whatever it shows, so it doesn't twitch from 59 to 60
    const float number_w = std::max(TextWidth(number, shown), TextWidth(number, "000"));
    const float unit_w = TextWidth(unit, "FPS");
    const ImVec2 size(std::round(Px(kSimplePadX) * 2 + number_w + Px(kUnitGap) + unit_w),
                      std::round(Px(kSimplePadY) * 2 + Px(kNumberSize)));
    const ImVec2 min = Place(io, corner, size);
    DrawBox(dl, min, ImVec2(min.x + size.x, min.y + size.y));
    const float top = min.y + Px(kSimplePadY);
    // right-aligned in its width, so the digits stay by FPS
    const float number_right = min.x + Px(kSimplePadX) + number_w;
    PaintText(dl, ImVec2(std::round(number_right - TextWidth(number, shown)), std::round(top)), number,
              HealthColor(HealthFor(reading.game_fps, reading.target_fps)), shown);
    // its line's foot on the number's
    PaintText(dl, ImVec2(std::round(number_right + Px(kUnitGap)), std::round(top + Px(kNumberSize - kUnitSize) - Px(2))),
              unit, color::kMuted, "FPS");
}

void DrawDetailed(ImDrawList* dl, const ImGuiIO& io, const FpsReading& reading, ScreenCorner corner) {
    const TextStyle label = kCaps(kLabelSize);
    const TextStyle value = kPlain(kValueSize);
    const std::vector<FpsLine> lines = DetailedFpsLines(reading);
    float label_w = 0;
    for (const FpsLine& line : lines) label_w = std::max(label_w, TextWidth(label, line.label));
    // as wide as the widest a value gets, so the box keeps its size
    float value_w = std::max(TextWidth(value, "000.0 fps"), TextWidth(value, "000.00 ms"));
    for (const FpsLine& line : lines) value_w = std::max(value_w, TextWidth(value, line.value));
    const auto groups = std::count_if(lines.begin(), lines.end(), [](const FpsLine& l) { return l.group_start; });
    const ImVec2 size(std::round(Px(kDetailPadX) * 2 + label_w + Px(kColumnGap) + value_w),
                      std::round(Px(kDetailPadY) * 2 + Px(kRowHeight) * float(lines.size()) +
                                 Px(kGroupGap) * float(groups)));
    const ImVec2 min = Place(io, corner, size);
    DrawBox(dl, min, ImVec2(min.x + size.x, min.y + size.y));
    const float label_x = min.x + Px(kDetailPadX);
    const float value_right = min.x + size.x - Px(kDetailPadX);
    float y = min.y + Px(kDetailPadY);
    for (size_t i = 0; i < lines.size(); ++i) {
        const FpsLine& line = lines[i];
        if (line.group_start) {
            const float rule_y = std::round(y + Px(kGroupGap) * 0.5f - Px(3));
            dl->AddLine(ImVec2(label_x, rule_y), ImVec2(value_right, rule_y),
                        SimpleLook() ? color::kFlatRule : color::kHairline, std::max(1.0f, std::round(Px(1))));
            y += Px(kGroupGap);
        }
        // the label's caps sit on the value's line
        PaintText(dl, ImVec2(std::round(label_x), std::round(y + Px(kValueSize - kLabelSize) - Px(1))), label,
                  color::kMuted, line.label);
        const ImU32 tint = i == 0 ? HealthColor(HealthFor(reading.game_fps, reading.target_fps)) : color::kText;
        PaintText(dl, ImVec2(std::round(value_right - TextWidth(value, line.value)), std::round(y)), value, tint,
                  line.value);
        y += Px(kRowHeight);
    }
}

}  // namespace

void DrawFpsCounter(ImDrawList* dl, const ImGuiIO& io, const FpsReading& reading, FpsCounterStyle style,
                    ScreenCorner corner) {
    // the whole window, not the ImGui window's padded inside
    dl->PushClipRect(ImVec2(0, 0), io.DisplaySize, false);
    if (style == FpsCounterStyle::kDetailed) {
        DrawDetailed(dl, io, reading, corner);
    } else {
        DrawSimple(dl, io, reading, corner);
    }
    dl->PopClipRect();
}

}  // namespace band3::launcher::ui
