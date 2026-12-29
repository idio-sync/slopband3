#pragma once
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "motion.h"
#include "navigation.h"

// Where the cursor goes on a screen of cards (board.h), apart from drawing
// them: the nearest card the way that was pressed. Pure.

namespace band3::launcher::ui {

// the card reached from `from` by up, down, left or right; `from` when there's
// none that way. A card beside or under this one comes before one off to a side.
int NextCard(std::span<const Rect> cards, int from, Action direction);

// how far a list `height` tall scrolls in an area `area` tall, from `scroll`,
// for `top` to `bottom` (in the list) to show
float ScrollToShow(float scroll, float top, float bottom, float height, float area);

}
