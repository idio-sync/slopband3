#pragma once
#include <string_view>

// The mouse pointer over band3's window (mouse_cursor), apart from the window
// (mouse_cursor_dialog.h) so it can be unit tested.

namespace band3::input {

enum class MouseCursor {
    kShow,
    // hidden while the mouse is still, back when it moves
    kIdle,
    kHide,
};

// "idle" and "hide"; anything else shows it
MouseCursor MouseCursorFrom(std::string_view setting);

// What the pointer does now: the setting's, except that it always shows while
// band3 needs it (`needed`: the launcher, the pause menu, a window under it)
MouseCursor MouseCursorNow(MouseCursor setting, bool needed);

}
