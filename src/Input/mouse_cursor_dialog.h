#pragma once
#include <chrono>
#include <functional>
#include <rex/ui/imgui_dialog.h>

namespace band3::input {

// Hides the window's mouse pointer as mouse_cursor says (mouse_cursor.h).
// Draws nothing: it checks once a frame, so a changed setting or a menu
// opening counts at once. `launcher_up` says whether the launcher is showing.
class MouseCursorDialog : public rex::ui::ImGuiDialog {
public:
    explicit MouseCursorDialog(std::function<bool()> launcher_up)
        : rex::ui::ImGuiDialog(nullptr), launcher_up_(std::move(launcher_up)) {}

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    std::function<bool()> launcher_up_;
    // the mouse last moved or was pressed
    std::chrono::steady_clock::time_point moved_ = std::chrono::steady_clock::now();
    // band3 hid the pointer, so band3 shows it again
    bool hid_ = false;
};

}
