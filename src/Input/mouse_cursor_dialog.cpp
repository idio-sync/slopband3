#include "mouse_cursor_dialog.h"
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/window.h>
#include "src/Input/input_system.h"
#include "src/Input/mouse_cursor.h"
#include "src/settings.h"

namespace band3::input {

namespace {

using Visibility = rex::ui::Window::CursorVisibility;

Visibility VisibilityFor(MouseCursor cursor) {
    switch (cursor) {
    case MouseCursor::kIdle:
        return Visibility::kAutoHidden;
    case MouseCursor::kHide:
        return Visibility::kHidden;
    default:
        return Visibility::kVisible;
    }
}

}

void MouseCursorDialog::OnDraw(ImGuiIO& io) {
    // the SDK's mouse look (mnk_mouse) hides the pointer while it has the
    // mouse, and puts back what it found when it lets go
    if (!window_ || window_->IsMouseCaptureRequested()) return;
    // WantCaptureMouse: over a window band3 or the SDK draws, or under one of
    // the SDK's message boxes
    const bool needed = launcher_up_() || GameInputBlocked() || io.WantCaptureMouse;
    const Visibility visibility =
        VisibilityFor(MouseCursorNow(MouseCursorFrom(REXCVAR_GET(mouse_cursor)), needed));
    if (window_->GetCursorVisibility() == visibility) return;
    window_->SetCursorVisibility(visibility);
    REXLOG_DEBUG("mouse pointer: {}", visibility == Visibility::kVisible      ? "shown"
                                      : visibility == Visibility::kAutoHidden ? "hidden while still"
                                                                              : "hidden");
}

}
