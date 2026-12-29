#include "board.h"
#include <algorithm>
#include <iterator>
#include "src/Launcher/launcher_style.h"
#include "hub_model.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr float kPad = 20;
constexpr ImU32 kCardEdge = IM_COL32(90, 150, 220, 85);
constexpr ImU32 kLineEdge = IM_COL32(255, 255, 255, 40);
constexpr ImU32 kFretColors[] = {color::kFretGreen, color::kFretRed, color::kFretYellow, color::kFretBlue,
                                 color::kFretOrange};

float Rounding(Card::Look look) { return look == Card::Look::kCard ? 5.0f : 3.0f; }

void DrawBase(ImDrawList* dl, ImVec2 min, ImVec2 max, const Card& card) {
    const float round = Px(Rounding(card.look)), thin = std::max(1.0f, Px(1));
    switch (card.look) {
    case Card::Look::kCard:
        dl->AddRectFilled(min, max, SimpleLook() ? color::kFlatPanel : color::kPanelFill, round);
        dl->AddRect(min, max, card.chosen ? color::kGood : SimpleLook() ? color::kFlatPanelEdge : kCardEdge, round, 0,
                    card.chosen ? Px(2) : std::max(1.0f, Px(1.5f)));
        break;
    case Card::Look::kButton:
    case Card::Look::kBig: dl->AddRectFilled(min, max, SimpleLook() ? color::kFlatAction : IM_COL32(255, 255, 255, 28), round); break;
    case Card::Look::kLine:
    case Card::Look::kRow: dl->AddRectFilled(ImVec2(min.x, max.y - thin), max, kLineEdge); break;
    case Card::Look::kLink: break;
    }
}

// a button's label: its caps, a mouse or a controller picks the whole card
void DrawAction(ImDrawList* dl, ImVec2 pos, std::string_view text, ImU32 color) {
    const TextStyle style = kCaps(text::kHelp);
    const float w = PaintText(dl, pos, style, color, text);
    const float x = pos.x + w + Px(9), y = pos.y + Px(text::kHelp) * 0.5f, h = Px(5);
    dl->AddTriangleFilled(ImVec2(x, y - h), ImVec2(x, y + h), ImVec2(x + h * 1.2f, y), color);
}

// the five frets across the card, each with its button under it. A button with
// two names ("LB / L1") has the second under the first.
float DrawFrets(ImDrawList* dl, ImVec2 pos, float width, const std::vector<std::string>& frets, ImU32 text) {
    const float cell = width / float(std::size(kFretColors)), radius = Px(17);
    float lines = 1;
    for (size_t f = 0; f < std::min(frets.size(), std::size(kFretColors)); f++) {
        const ImVec2 center(pos.x + cell * (float(f) + 0.5f), pos.y + radius + Px(2));
        dl->AddCircleFilled(center, radius, kFretColors[f]);
        dl->AddCircle(center, radius, IM_COL32(255, 255, 255, 235), 0, Px(2));
        std::string_view name = frets[f];
        const size_t split = name.find(" / ");
        const auto line = [&](std::string_view part, float n, ImU32 color) {
            const TextStyle style = kPlain(n == 0 ? text::kBody : text::kChip);
            const float w = std::min(TextWidth(style, part), cell - Px(2));
            PaintText(dl, ImVec2(center.x - w * 0.5f, center.y + radius + Px(5 + 21 * n)), style, color, part, cell - Px(2));
        };
        line(name.substr(0, split), 0, text);
        if (split != std::string_view::npos) {
            line(name.substr(split + 3), 1, text);
            lines = 2;
        }
    }
    return Px(2 + 34 + 5 + 21 * lines);
}

void DrawFace(ImDrawList* dl, ImVec2 min, ImVec2 max, const Card& card, bool lit) {
    const ImU32 strong = lit ? color::kOnYellow : color::kText, soft = lit ? color::kOnYellow : color::kMuted;
    const float middle = (min.y + max.y) * 0.5f;
    switch (card.look) {
    case Card::Look::kButton: {
        const TextStyle style = kCaps(text::kCategory);
        PaintText(dl, ImVec2(min.x + Px(kPad), middle - Px(style.size) * 0.5f), style, strong, card.title,
                  max.x - min.x - Px(kPad * 2));
        return;
    }
    case Card::Look::kBig: {
        const TextStyle style = kCaps(text::kHubMenu);
        PaintText(dl, ImVec2(min.x + Px(kPad), middle - Px(style.size) * 0.5f), style, strong, card.title);
        return;
    }
    case Card::Look::kLink: {
        const TextStyle style = kPlain(text::kBody);
        PaintText(dl, ImVec2(min.x + Px(10), middle - Px(style.size) * 0.5f), style, lit ? strong : color::kSoft, card.title,
                  max.x - min.x - Px(20));
        return;
    }
    case Card::Look::kRow: {
        PaintText(dl, ImVec2(min.x + Px(12), middle - Px(text::kBody) * 0.5f), kPlain(text::kBody), soft, card.title);
        const float action = TextWidth(kCaps(text::kHelp), card.action) + Px(40);
        PaintText(dl, ImVec2(min.x + Px(124), middle - Px(text::kRow) * 0.5f), kPlain(text::kRow), strong, card.text,
                  max.x - min.x - Px(124) - action);
        DrawAction(dl, ImVec2(max.x - action + Px(10), middle - Px(text::kHelp) * 0.5f), card.action, strong);
        return;
    }
    case Card::Look::kCard:
    case Card::Look::kLine: break;
    }
    const bool line = card.look == Card::Look::kLine;
    const float pad = Px(line ? 12 : kPad), left = min.x + pad, width = max.x - min.x - pad * 2;
    float y = min.y + Px(line ? 9 : 14);
    float mark = 0;
    if (!card.mark.empty()) {
        mark = TextWidth(kPlain(text::kBody), card.mark);
        PaintText(dl, ImVec2(max.x - pad - mark, y + Px(4)), kPlain(text::kBody), lit ? strong : card.mark_off ? color::kMuted : color::kGood,
                  card.mark);
        mark += Px(12);
    }
    const TextStyle title = kPlain(line ? text::kRow : text::kPanelHeading);
    PaintText(dl, ImVec2(left, y), title, strong, card.title, width - mark);
    y += Px(title.size + 3);
    if (!card.frets.empty()) y += Px(8) + DrawFrets(dl, ImVec2(left, y + Px(8)), width, card.frets, strong) + Px(6);
    if (!card.text.empty()) {
        for (const std::string& part : WrapText(kPlain(text::kBody), card.text, width)) {
            PaintText(dl, ImVec2(left, y), kPlain(text::kBody), soft, part);
            y += Px(text::kBodyLine);
        }
    }
    if (!card.path.empty()) {
        // its end says the most: the start is what's cut
        const std::string path =
            ShortPath(card.path, width, [](std::string_view s) { return TextWidth(kPlain(text::kBody), s); });
        PaintText(dl, ImVec2(left, y), kPlain(text::kBody), soft, path, width);
    }
    if (!card.action.empty()) DrawAction(dl, ImVec2(left, max.y - Px(12 + text::kHelp)), card.action, strong);
}

}

void Board::Reset(std::string id) {
    selected_ = std::move(id);
    scroll_ = 0;
    reveal_ = true;
    glide_.Reset();
}

int Board::Selected(const std::vector<Card>& cards) const {
    if (cards.empty()) return -1;
    const auto it = std::ranges::find(cards, selected_, &Card::id);
    return selected_.empty() || it == cards.end() ? 0 : int(it - cards.begin());
}

void Board::Move(const std::vector<Card>& cards, Action direction) {
    std::vector<Rect> at;
    for (const Card& c : cards) at.push_back(c.at);
    const int next = NextCard(at, Selected(cards), direction);
    if (next < 0) return;
    selected_ = cards[size_t(next)].id;
    reveal_ = true;
}

int Board::Draw(ImDrawList* dl, const Page& page, const ImGuiIO& io, const ScreenInput& input, const Skin& skin,
                const std::vector<Card>& cards, bool mouse) {
    const int current = Selected(cards);
    ImVec2 list_min, list_max;
    if (list_) {
        list_min = page.At(list_->x0, list_->y0), list_max = page.At(list_->x1, list_->y1);
        float height = 0;
        for (const Card& c : cards) {
            if (c.scrolls) height = std::max(height, c.at.y1 - list_->y0);
        }
        const float area = list_->y1 - list_->y0;
        if (mouse && io.MouseWheel != 0 && ImGui::IsMouseHoveringRect(list_min, list_max)) scroll_ -= io.MouseWheel * 60;
        scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, height - area));
        if (reveal_ && current >= 0 && cards[size_t(current)].scrolls) {
            const Rect& r = cards[size_t(current)].at;
            scroll_ = ScrollToShow(scroll_, r.y0 - list_->y0, r.y1 - list_->y0, height, area);
        }
    }
    reveal_ = false;
    const auto on_screen = [&](const Card& c) {
        const float shift = c.scrolls && list_ ? scroll_ : 0;
        return ToRect(page.At(c.at.x0, c.at.y0 - shift), page.At(c.at.x1, c.at.y1 - shift));
    };
    Rect bar;
    if (current >= 0) {
        const Card& c = cards[size_t(current)];
        const float shift = c.scrolls && list_ ? scroll_ : 0;
        bar = glide_.Follow(ToRect(page.At(c.at.x0, c.at.y0), page.At(c.at.x1, c.at.y1)), ImGui::GetTime(),
                            page.At(0, -shift).y - page.At(0, 0).y);
    }
    int clicked = -1;
    // all the cards, then the cursor, then what's on them
    for (const bool faces : {false, true}) {
        for (size_t i = 0; i < cards.size(); i++) {
            const Card& c = cards[i];
            const Rect r = on_screen(c);
            const bool clip = c.scrolls && list_;
            if (clip) dl->PushClipRect(list_min, list_max, true);
            if (!faces) {
                DrawBase(dl, RectMin(r), RectMax(r), c);
            } else {
                if (int(i) == current) DrawHighlight(dl, RectMin(bar), RectMax(bar), skin, Px(Rounding(c.look)));
            }
            if (clip) dl->PopClipRect();
        }
    }
    for (size_t i = 0; i < cards.size(); i++) {
        const Card& c = cards[i];
        const Rect r = on_screen(c);
        const ImVec2 min = RectMin(r), max = RectMax(r);
        const bool clip = c.scrolls && list_;
        if (clip) dl->PushClipRect(list_min, list_max, true);
        SplitByBar(dl, min, max, bar, [&](bool lit) { DrawFace(dl, min, max, c, lit); });
        if (clip) dl->PopClipRect();
        if (mouse && ImGui::IsMouseHoveringRect(min, max) && (!clip || ImGui::IsMouseHoveringRect(list_min, list_max))) {
            if (input.MouseMoved() || input.Clicked()) selected_ = c.id;
            if (input.Clicked()) clicked = int(i);
        }
    }
    return clicked;
}

void DrawSetupHeader(ImDrawList* dl, const Page& page, const Skin& skin, std::string_view title,
                     const std::optional<SetupSteps>& steps, std::string_view text, float right) {
    DrawTitle(dl, page.At(40, 14), title);
    DrawStrip(dl, page.At(0, 96), page.At(right, 136), skin);
    if (!steps) {
        PaintText(dl, page.At(40, 104), kCaps(text::kStrip), color::kStripText, text, Px(right - 80));
        return;
    }
    const TextStyle style = kCaps(text::kStrip);
    float x = page.At(40, 0).x;
    for (size_t i = 0; i < steps->names.size(); i++) {
        const bool done = int(i) < steps->now, now = int(i) == steps->now;
        const float y = page.At(0, 104).y;
        if (done) {
            // a tick
            const ImVec2 tick[] = {ImVec2(x, y + Px(12)), ImVec2(x + Px(5), y + Px(17)), ImVec2(x + Px(14), y + Px(6))};
            dl->AddPolyline(tick, 3, color::kGood, 0, Px(3));
            x += Px(22);
        }
        const std::string name = done ? steps->names[i] : std::to_string(i + 1) + "  " + steps->names[i];
        const float w = PaintText(dl, ImVec2(x, y), style, now ? color::kText : done ? color::kSoft : color::kMuted, name);
        if (now) dl->AddRectFilled(ImVec2(x, page.At(0, 132).y), ImVec2(x + w, page.At(0, 136).y), color::kYellow);
        x += w + Px(44);
    }
}

float DrawPageText(ImDrawList* dl, const Page& page, float x, float y, float width, std::string_view text, ImU32 color,
                   float size) {
    const float line = size + 4;
    float height = 0;
    for (const std::string& part : WrapText(kPlain(size), text, Px(width))) {
        PaintText(dl, page.At(x, y + height), kPlain(size), color, part);
        height += line;
    }
    return height;
}

}
