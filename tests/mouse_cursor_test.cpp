// Checks when the mouse pointer hides (src/Input/mouse_cursor.cpp).

#include <doctest/doctest.h>
#include "src/Input/mouse_cursor.h"

using namespace band3::input;

TEST_CASE("mouse_cursor's values, and anything else shows the pointer") {
    CHECK(MouseCursorFrom("show") == MouseCursor::kShow);
    CHECK(MouseCursorFrom("idle") == MouseCursor::kIdle);
    CHECK(MouseCursorFrom("hide") == MouseCursor::kHide);
    CHECK(MouseCursorFrom("") == MouseCursor::kShow);
    CHECK(MouseCursorFrom("off") == MouseCursor::kShow);
}

TEST_CASE("the pointer shows while band3's menus need it, whatever the setting") {
    for (const MouseCursor setting : {MouseCursor::kShow, MouseCursor::kIdle, MouseCursor::kHide}) {
        CHECK(MouseCursorNow(setting, true) == MouseCursor::kShow);
        CHECK(MouseCursorNow(setting, false) == setting);
    }
}
