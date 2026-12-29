#include "item_list.h"
#include <algorithm>
#include "src/sdk_compat/filesystem.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr float kLeft = 40, kRight = 890, kTop = 140, kBottom = 652;
constexpr float kBandHeight = 34, kRowPitch = 41, kRowHeight = 40, kGap = 6;
constexpr float kPanelX = 932, kPanelWidth = 298;

std::vector<int> Rows(const std::vector<ListItem>& items) {
    std::vector<int> rows;
    for (int i = 0; i < int(items.size()); i++) {
        if (items[size_t(i)].kind == ListItem::Kind::kRow) rows.push_back(i);
    }
    return rows;
}

}

void ItemList::Reset() {
    selected_ = 0;
    scroll_ = 0;
    reveal_ = true;
}

int ItemList::Selected(const std::vector<ListItem>& items) const {
    const std::vector<int> rows = Rows(items);
    if (rows.empty()) return -1;
    return rows[size_t(std::clamp(selected_, 0, int(rows.size()) - 1))];
}

void ItemList::Move(const std::vector<ListItem>& items, int delta) {
    const int count = int(Rows(items).size());
    selected_ = MoveSelection(std::clamp(selected_, 0, std::max(0, count - 1)), delta, count, false);
    reveal_ = true;
}

int ItemList::Draw(ImDrawList* dl, const Page& page, const ImGuiIO& io, const ScreenInput& input, const Skin& skin,
                   const std::vector<ListItem>& items, bool mouse) {
    std::vector<float> ys;
    float y = 0;
    for (size_t i = 0; i < items.size(); i++) {
        const bool band = items[i].kind == ListItem::Kind::kBand;
        if (band && i > 0) y += kGap;
        ys.push_back(y);
        y += band ? kBandHeight : kRowPitch;
    }
    const int current = Selected(items);
    const float area = kBottom - kTop;
    if (reveal_ && current >= 0) {
        const float sy = ys[size_t(current)];
        if (sy < scroll_ + kBandHeight) scroll_ = std::max(0.0f, sy - kBandHeight);
        if (sy + kRowHeight > scroll_ + area) scroll_ = sy + kRowHeight - area;
        reveal_ = false;
    }
    const ImVec2 amin = page.At(kLeft, kTop), amax = page.At(kRight, kBottom);
    if (mouse && ImGui::IsMouseHoveringRect(amin, amax) && io.MouseWheel != 0) scroll_ -= io.MouseWheel * kRowPitch * 3;
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, y - area));
    Rect bar;
    if (current >= 0) {
        const float sy = ys[size_t(current)];
        bar = glide_.Follow(ToRect(page.At(kLeft, kTop + sy), page.At(kRight, kTop + sy + kRowHeight)), ImGui::GetTime(),
                            page.At(0, -scroll_).y - page.At(0, 0).y);
    } else {
        glide_.Reset();
    }
    int clicked = -1, row = 0;
    dl->PushClipRect(amin, amax, true);
    for (size_t i = 0; i < items.size(); i++) {
        const ListItem& item = items[i];
        const float top = kTop + ys[i] - scroll_;
        if (item.kind == ListItem::Kind::kBand) {
            DrawBand(dl, page.At(kLeft, top), page.At(kRight, top + kBandHeight), item.label, BandKind::kSection, skin,
                     false, item.value);
            continue;
        }
        if (item.kind == ListItem::Kind::kNote) {
            PaintText(dl, page.At(kLeft + 20, top + 9), kPlain(text::kBody), color::kMuted, item.label,
                      Px(kRight - kLeft - 40));
            continue;
        }
        const int index = row++;
        if (top > kBottom || top + kRowHeight < kTop) continue;
        RowLook look;
        look.label = item.label;
        look.value = item.value;
        look.selected = int(i) == current;
        look.bar = &bar;
        look.value_caps = true;
        look.action = item.action;
        look.on = item.on;
        const ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kRowHeight);
        DrawRow(dl, min, max, look, skin);
        if (mouse && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseHoveringRect(amin, amax)) {
            if (input.MouseMoved()) selected_ = index;
            if (input.Clicked()) {
                selected_ = index;
                clicked = int(i);
            }
        }
    }
    dl->PopClipRect();
    return clicked;
}

PanelText::PanelText(ImDrawList* dl, const Page& page, const Skin& skin) : dl_(dl), page_(page), skin_(skin) {
    DrawPanel(dl, page.At(906, 30), page.At(1256, 650), skin);
}

void PanelText::Heading(std::string_view text) {
    for (const std::string& line : WrapText(kCaps(text::kPanelHeading), text, Px(kPanelWidth))) {
        PaintText(dl_, page_.At(kPanelX, y_), kCaps(text::kPanelHeading), color::kText, line);
        y_ += text::kPanelHeading + 4;
    }
    DrawRule(dl_, page_.At(kPanelX, y_ + 6), page_.At(kPanelX + kPanelWidth, y_ + 10), skin_);
    y_ += 22;
}

void PanelText::Para(std::string_view text, ImU32 color) {
    for (const std::string& line : WrapText(kPlain(text::kBody), text, Px(kPanelWidth))) {
        PaintText(dl_, page_.At(kPanelX, y_), kPlain(text::kBody), color, line);
        y_ += text::kBodyLine;
    }
}

std::string ShownPath(const std::filesystem::path& path) {
    return rex::string::PathToUTF8(std::filesystem::path(path).make_preferred());
}

}
