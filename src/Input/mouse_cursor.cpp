#include "mouse_cursor.h"

namespace band3::input {

MouseCursor MouseCursorFrom(std::string_view setting) {
    if (setting == "idle") return MouseCursor::kIdle;
    if (setting == "hide") return MouseCursor::kHide;
    return MouseCursor::kShow;
}

MouseCursor MouseCursorNow(MouseCursor setting, bool needed) {
    return needed ? MouseCursor::kShow : setting;
}

}
