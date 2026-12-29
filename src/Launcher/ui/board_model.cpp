#include "board_model.h"
#include <algorithm>
#include <cmath>

namespace band3::launcher::ui {

int NextCard(std::span<const Rect> cards, int from, Action direction) {
    if (from < 0 || size_t(from) >= cards.size()) return cards.empty() ? -1 : 0;
    const Rect& at = cards[size_t(from)];
    const bool vertical = direction == Action::kUp || direction == Action::kDown;
    const bool forward = direction == Action::kDown || direction == Action::kRight;
    if (!vertical && direction != Action::kLeft && direction != Action::kRight) return from;
    int best = from;
    float best_score = 0, best_offset = 0;
    for (int i = 0; i < int(cards.size()); i++) {
        if (i == from) continue;
        const Rect& c = cards[size_t(i)];
        // how far along, and how far off to the side
        const float gap = vertical ? (forward ? c.y0 - at.y1 : at.y0 - c.y1) : (forward ? c.x0 - at.x1 : at.x0 - c.x1);
        if (gap < -1) continue;
        const float side = vertical ? std::max({0.0f, c.x0 - at.x1, at.x0 - c.x1})
                                    : std::max({0.0f, c.y0 - at.y1, at.y0 - c.y1});
        const float offset = vertical ? std::abs(c.x0 - at.x0) : std::abs(c.y0 - at.y0);
        const float score = gap + side * 4;
        if (best == from || score < best_score || (score == best_score && offset < best_offset)) {
            best = i;
            best_score = score;
            best_offset = offset;
        }
    }
    return best;
}

float ScrollToShow(float scroll, float top, float bottom, float height, float area) {
    if (bottom > scroll + area) scroll = bottom - area;
    if (top < scroll) scroll = top;
    return std::clamp(scroll, 0.0f, std::max(0.0f, height - area));
}

}
