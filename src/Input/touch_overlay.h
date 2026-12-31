#pragma once
#include <rex/ui/imgui_dialog.h>

namespace band3::input {

// The touch screen's controls over the game (touch_controls): in a song the
// lanes' targets, lit as fingers land on them, with pause and overdrive; in the
// menus the buttons a tap on the menu itself doesn't cover. Only draws: the
// fingers are touch_driver.cpp's, which has the lanes and buttons where this
// last drew them.
class TouchOverlayDialog : public rex::ui::ImGuiDialog {
public:
    TouchOverlayDialog() : rex::ui::ImGuiDialog(nullptr) {}

protected:
    void OnDraw(ImGuiIO& io) override;
};

}
