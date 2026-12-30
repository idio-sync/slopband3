#include "box.h"
#include <algorithm>

namespace band3::launcher::ui {

ChoiceSpan VisibleChoices(std::span<const float> heights, float room, int first, int selected) {
    const int n = int(heights.size());
    // how many whole ones fit from `from`, one at least
    const auto fit = [&](int from) {
        float used = 0;
        int count = 0;
        while (from + count < n && (count == 0 || used + heights[size_t(from + count)] <= room)) {
            used += heights[size_t(from + count)];
            count++;
        }
        return count;
    };
    if (n == 0) return {};
    first = std::clamp(first, 0, n - 1);
    if (selected >= 0 && selected < n) {
        first = std::min(first, selected);
        while (selected >= first + fit(first)) first++;
    }
    while (first > 0 && first - 1 + fit(first - 1) == n) first--;
    return {first, fit(first)};
}

std::optional<int> StepBox(Box& box, Action action) {
    const int count = static_cast<int>(box.options.size());
    if (count == 0) return std::nullopt;
    switch (action) {
    case Action::kUp: box.selected = MoveSelection(box.selected, -1, count, true); break;
    case Action::kDown: box.selected = MoveSelection(box.selected, 1, count, true); break;
    case Action::kSelect: return box.selected;
    case Action::kBack:
        if (box.cancel >= 0 && box.cancel < count) return box.cancel;
        break;
    default: break;
    }
    return std::nullopt;
}

}
