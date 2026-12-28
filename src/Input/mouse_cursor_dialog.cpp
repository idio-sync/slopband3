#include "mouse_cursor_dialog.h"
#include <imgui.h>
#include <rex/hid/input_system.h>
#include <rex/logging/logger.h>
#include <rex/module.h>
#include "src/Input/input_system.h"
#include "src/Input/mouse_cursor.h"
#include "src/sdk_compat/cvar.h"
#include "src/settings.h"
#include "src/window_mode.h"

namespace band3::input {

namespace {

// how long the mouse is still before "idle" hides the pointer, as v0.10's
// window had it (kDefaultCursorAutoHideMilliseconds)
constexpr auto kStill = std::chrono::milliseconds(3333);

// the SDK's mouse look (mnk_mouse) hides the pointer while it has the mouse,
// and shows it when it lets go
bool MouseLookHasPointer() {
    const auto* input = REX_INTERFACE(rex::hid::IInputSystem);
    return input && input->GetPointerModeToApply() != rex::PointerMode::kFree;
}

}

void MouseCursorDialog::OnDraw(ImGuiIO& io) {
    const auto now = std::chrono::steady_clock::now();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || ImGui::IsAnyMouseDown()) moved_ = now;
    if (MouseLookHasPointer()) return;
    // WantCaptureMouse: over a window band3 or the SDK draws, or under one of
    // the SDK's message boxes
    const bool needed = launcher_up_() || GameInputBlocked() || io.WantCaptureMouse;
    const MouseCursor cursor = MouseCursorNow(MouseCursorFrom(REXCVAR_GET(mouse_cursor)), needed);
    const bool hide = cursor == MouseCursor::kHide || (cursor == MouseCursor::kIdle && now - moved_ >= kStill);
    if (hide) {
        if (!window_mode::PointerShown()) return;
        window_mode::ShowPointer(false);
        if (!hid_) REXLOG_DEBUG("mouse pointer: hidden");
        hid_ = true;
    } else if (hid_) {
        window_mode::ShowPointer(true);
        REXLOG_DEBUG("mouse pointer: shown");
        hid_ = false;
    }
}

}
