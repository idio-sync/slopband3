#pragma once
#include <functional>
#include <rex/ui/imgui_dialog.h>

namespace rex::ui {
class Window;
}

namespace band3::input {

// Hides the window's mouse pointer as mouse_cursor says (mouse_cursor.h).
// Draws nothing: it checks once a frame, so a changed setting or a menu
// opening counts at once. `launcher_up` says whether the launcher is showing.
class MouseCursorDialog : public rex::ui::ImGuiDialog {
public:
    MouseCursorDialog(rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::Window* window,
                      std::function<bool()> launcher_up)
        : rex::ui::ImGuiDialog(imgui_drawer), window_(window),
          launcher_up_(std::move(launcher_up)) {}

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    rex::ui::Window* window_;
    std::function<bool()> launcher_up_;
};

}
