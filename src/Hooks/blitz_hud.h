#pragma once
#include <functional>
#include <imgui.h>
#include <rex/ui/imgui_dialog.h>
#include "src/Hooks/blitz.h"

// Blitz's overlay, left of the highway: each part with its multiplier and how
// far it is to the next, which one is being played, how high they can go, how
// close the checkpoint is, and the streak's bonuses. Drawn while a song is
// being played in Blitz, from the game thread's snapshot (blitz.h's Now), under
// band3's own menus; takes no input.

namespace band3::blitz {

class HudDialog : public rex::ui::ImGuiDialog {
public:
    // `covered` says whether band3's in-game menus are up
    HudDialog(rex::ui::ImGuiDrawer* imgui_drawer, std::function<bool()> covered);

    // hidden while the launcher is up
    void set_hidden(bool hidden) { hidden_ = hidden; }

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    std::function<bool()> covered_;
    bool hidden_ = false;
    // when the last checkpoint and bonus came, in ImGui's time, to show them a while
    uint32_t checkpoints_ = 0;
    uint32_t bonuses_ = 0;
    double checkpoint_at_ = -1e9;
    double bonus_at_ = -1e9;
};

}  // namespace band3::blitz
