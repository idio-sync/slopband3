#include "controls.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "src/Launcher/launcher_style.h"

namespace band3::launcher::ui {

namespace {

ImVec4 Color(ImU32 color) { return ImGui::ColorConvertU32ToFloat4(color); }

ImVec4 Color(ImU32 color, float alpha) {
    ImVec4 out = Color(color);
    out.w *= alpha;
    return out;
}

// dark text on the light colours (yellow, green, orange), white on the dark
ImU32 InkOn(ImU32 fill) {
    const ImVec4 c = Color(fill);
    return c.x * 0.30f + c.y * 0.59f + c.z * 0.11f > 0.5f ? color::kOnYellow : color::kText;
}

// the caps on a button, and a slider's label column
constexpr float kButtonText = 18;
constexpr float kLabelWidth = 150;

void CenterText(ImDrawList* dl, ImVec2 min, ImVec2 max, const TextStyle& style, ImU32 ink, const char* text) {
    PaintText(dl,
              ImVec2((min.x + max.x - TextWidth(style, text)) * 0.5f, (min.y + max.y - Px(style.size)) * 0.5f),
              style, ink, text);
}

}

void ApplyThemeStyle(ImGuiStyle& style) {
    const bool flat = SimpleLook();
    style.FramePadding = ImVec2(Px(10), Px(7));
    style.ItemSpacing = ImVec2(Px(8), Px(7));
    style.CellPadding = ImVec2(Px(10), Px(4));
    style.FrameRounding = Px(4);
    style.GrabRounding = Px(3);
    style.GrabMinSize = Px(10);
    style.PopupRounding = Px(3);
    style.ScrollbarSize = Px(10);
    style.ScrollbarRounding = Px(5);

    const ImVec4 clear(0, 0, 0, 0);
    const ImVec4 band = Color(flat ? color::kFlatBand : color::kTeal);
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = Color(color::kText);
    c[ImGuiCol_TextDisabled] = Color(color::kMuted);
    c[ImGuiCol_WindowBg] = clear;
    c[ImGuiCol_PopupBg] = Color(flat ? color::kFlatPanel : color::kNavy);
    c[ImGuiCol_Border] = Color(flat ? color::kFlatPanelEdge : color::kTealEdge);
    // a slider's trough, its level's fill drawn under it (SliderFill)
    c[ImGuiCol_FrameBg] = Color(IM_COL32_WHITE, 0.12f);
    c[ImGuiCol_FrameBgHovered] = Color(IM_COL32_WHITE, 0.18f);
    c[ImGuiCol_FrameBgActive] = Color(IM_COL32_WHITE, 0.18f);
    c[ImGuiCol_SliderGrab] = Color(color::kLevelKnob);
    c[ImGuiCol_SliderGrabActive] = Color(color::kYellow);
    // a collapsing heading, as a band
    c[ImGuiCol_Header] = band;
    c[ImGuiCol_HeaderHovered] = Color(color::kLevel, 0.8f);
    c[ImGuiCol_HeaderActive] = Color(color::kLevel);
    c[ImGuiCol_Separator] = Color(color::kHairline);
    c[ImGuiCol_TableHeaderBg] = band;
    c[ImGuiCol_TableRowBg] = Color(flat ? color::kFlatRow : color::kRowShade);
    c[ImGuiCol_TableRowBgAlt] = flat ? Color(color::kFlatPage) : Color(IM_COL32_BLACK, 0.2f);
    c[ImGuiCol_TableBorderStrong] = Color(color::kHairline);
    c[ImGuiCol_TableBorderLight] = Color(color::kHairline);
    c[ImGuiCol_ScrollbarBg] = clear;
    c[ImGuiCol_ScrollbarGrab] = Color(IM_COL32_WHITE, 0.3f);
    c[ImGuiCol_ScrollbarGrabHovered] = Color(IM_COL32_WHITE, 0.45f);
    c[ImGuiCol_ScrollbarGrabActive] = Color(color::kYellow);
    // the window's own grip is drawn by whoever draws its frame
    c[ImGuiCol_ResizeGrip] = clear;
    c[ImGuiCol_ResizeGripHovered] = clear;
    c[ImGuiCol_ResizeGripActive] = clear;
    c[ImGuiCol_TextSelectedBg] = Color(color::kYellow, 0.35f);
    c[ImGuiCol_NavCursor] = Color(color::kYellow);
}

void Controls::Heading(std::string_view text, std::string_view right) const {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, Px(30));
    DrawBand(ImGui::GetWindowDrawList(), min, ImVec2(min.x + size.x, min.y + size.y), text, BandKind::kSection,
             skin_, false, right);
    ImGui::Dummy(size);
}

bool Controls::Item(const char* label, bool on, ImU32 tint) const {
    const TextStyle style = kCaps(kButtonText);
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(TextWidth(style, label) + Px(24), Px(40)), ImGui::GetFrameHeight());
    const ImVec2 max(min.x + size.x, min.y + size.y);
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool lit = on || ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rounding = Px(4), line = std::max(1.0f, Px(1.5f));
    ImU32 ink = color::kText;
    if (lit && tint) {
        dl->AddRectFilled(min, max, tint, rounding);
        ink = InkOn(tint);
    } else if (lit) {
        DrawHighlight(dl, min, max, skin_, rounding);
        ink = color::kOnYellow;
    } else {
        dl->AddRectFilled(min, max, SimpleLook() ? color::kFlatAction : color::kRowShade, rounding);
        if (tint) {
            dl->AddRectFilled(ImVec2(min.x + Px(5), max.y - Px(5)), ImVec2(max.x - Px(5), max.y - Px(2)), tint,
                              Px(1.5f));
        }
    }
    dl->AddRect(min, max, ImGui::GetColorU32(Color(color::kSoft, hovered ? 0.9f : 0.35f)), rounding, 0, line);
    CenterText(dl, min, max, style, ink, label);
    return clicked;
}

bool Controls::Button(const char* label, ImU32 tint) const { return Item(label, false, tint); }

bool Controls::Toggle(const char* label, bool* on, ImU32 tint) const {
    const bool clicked = Item(label, *on, tint);
    if (clicked) *on = !*on;
    return clicked;
}

bool Controls::PianoKey(const char* label, bool on, bool sharp, float width) const {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 size(Px(width), Px(38));
    const ImVec2 max(min.x + size.x, min.y + size.y);
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 ink = color::kOnYellow;
    if (on) {
        DrawHighlight(dl, min, max, skin_, Px(3));
    } else {
        dl->AddRectFilled(min, max, sharp ? IM_COL32(16, 18, 28, 255) : IM_COL32(226, 228, 234, 255), Px(3));
        if (sharp) ink = color::kText;
    }
    dl->AddRect(min, max,
                hovered ? color::kYellow : ImGui::GetColorU32(Color(color::kSoft, 0.35f)), Px(3), 0,
                std::max(1.0f, Px(hovered ? 2.0f : 1.0f)));
    CenterText(dl, min, max, kPlain(text::kChip), ink, label);
    return clicked;
}

int Controls::Row(const char* id, RowLook look, bool arrows) const {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(ImGui::GetContentRegionAvail().x, 1.0f), Px(36));
    const ImVec2 max(min.x + size.x, min.y + size.y);
    // rows sit one pixel apart, as the settings' do
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, Px(1)));
    const bool clicked = ImGui::InvisibleButton(id, size);
    ImGui::PopStyleVar();
    look.selected = ImGui::IsItemHovered();
    look.arrows = arrows && look.selected;
    int step = 0;
    if (clicked) {
        // the value ends short of the right arrow (DrawRow)
        const TextStyle style = look.value_caps ? kCaps(text::kValue) : kPlain(text::kValue);
        const float value_middle = max.x - Px(40) - TextWidth(style, look.value) * 0.5f;
        const float value_left = max.x - Px(40) - TextWidth(style, look.value) - Px(40);
        const float x = ImGui::GetIO().MousePos.x;
        step = arrows && x >= value_left && x < value_middle ? -1 : 1;
        if (arrows) NudgeArrow(step, ImGui::GetTime());
    }
    DrawRow(ImGui::GetWindowDrawList(), min, max, look, skin_);
    return step;
}

bool Controls::Level(const char* label, ImGuiDataType type, void* value, const void* low, const void* high,
                     const char* format, float fraction, int steps, std::string_view shown,
                     float width_720) const {
    const float left = ImGui::GetCursorPosX(), width = Px(width_720), height = ImGui::GetFrameHeight();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(left + Px(kLabelWidth));

    // the level up to the grab, which ImGui puts 2 px in from the ends
    // (SliderBehaviorT), and as wide as a step when the values are whole numbers
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const float inner = width - 4;
    const float step = steps > 0 ? inner / float(steps + 1) : 0.0f;
    const float grab = std::min(std::max(step, ImGui::GetStyle().GrabMinSize), inner);
    const float x = min.x + 2 + grab * 0.5f + (inner - grab) * std::clamp(fraction, 0.0f, 1.0f);
    dl->AddRectFilled(min, ImVec2(x, min.y + height), ImGui::GetColorU32(Color(color::kLevel, 0.8f)), Px(4),
                      ImDrawFlags_RoundCornersLeft);

    // the value goes right of it, where the grab can't cover it: ImGui's own,
    // in the middle, only shows while one is typed over it
    ImGui::PushID(label);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID typing_id = ImGui::GetID("typing");
    const bool typing = storage->GetBool(typing_id);
    if (!typing) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::SetNextItemWidth(width);
    const bool changed =
        ImGui::SliderScalar("##level", type, value, low, high, format, ImGuiSliderFlags_AlwaysClamp);
    if (!typing) ImGui::PopStyleColor();
    storage->SetBool(typing_id, ImGui::IsItemActive() && ImGui::GetIO().WantTextInput);
    ImGui::PopID();

    ImGui::SameLine();
    const TextStyle style = kPlain(text::kBody);
    PaintText(dl, ImVec2(min.x + width + Px(10), min.y + (height - Px(style.size)) * 0.5f), style, color::kText,
              shown);
    ImGui::Dummy(ImVec2(Px(46), height));
    return changed;
}

bool Controls::Slider(const char* label, int* value, int low, int high, float width) const {
    return Level(label, ImGuiDataType_S32, value, &low, &high, "%d",
                 float(*value - low) / float(std::max(high - low, 1)), high - low, std::to_string(*value), width);
}

bool Controls::Slider(const char* label, float* value, float low, float high, float width) const {
    char shown[16];
    std::snprintf(shown, sizeof(shown), "%.2f", *value);
    return Level(label, ImGuiDataType_Float, value, &low, &high, "%.2f", (*value - low) / (high - low), 0, shown,
                 width);
}

void Controls::TableHeader() const {
    const TextStyle style = kCaps(text::kChip);
    PushThemeFont(style);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int i = 0; i < ImGui::TableGetColumnCount(); i++) {
        if (!ImGui::TableSetColumnIndex(i)) continue;
        ImGui::TableHeader(Shown(style, ImGui::TableGetColumnName(i)).c_str());
    }
    ImGui::PopFont();
}

void Controls::Digits(std::string_view text) const {
    // the widest digit's; the few wider letters use the room beside them
    const float cell = ImGui::CalcTextSize("0").x + Px(1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
    float x = at.x;
    for (size_t i = 0; i < text.size(); i++) {
        const char* c = text.data() + i;
        if (*c == ' ') {
            x += cell * 0.6f;
            continue;
        }
        const float w = ImGui::CalcTextSize(c, c + 1).x;
        dl->AddText(ImVec2(std::round(x + (cell - w) * 0.5f), at.y), ink, c, c + 1);
        x += cell;
    }
    ImGui::Dummy(ImVec2(x - at.x, ImGui::GetTextLineHeight()));
}

void Controls::Fields(std::initializer_list<std::pair<const char*, std::string_view>> fields) const {
    bool first = true;
    for (const auto& [name, value] : fields) {
        if (!first) ImGui::SameLine(0, Px(18));
        first = false;
        ImGui::TextDisabled("%s", name);
        ImGui::SameLine(0, Px(6));
        Digits(value);
    }
}

}
