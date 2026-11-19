#pragma once
#include <functional>
#include <memory>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

// Head to Head's gauge, drawn over the game between the two highways where
// the text rope was (docs/superpowers/specs/2026-11-19-head-to-head-gauge-design.md):
// the game thread's snapshot (head_to_head_gauge.h's TheFeed), placed on the
// rope's centre as the game drew it, in the look of RB3's HUD
// (head_to_head_gauge_look.h), lettered in the readouts' own font. Draws
// nothing unless the snapshot says shown and anchored, nor while band3's own
// screens are up: the launcher (set_hidden) or the pause menu, its settings or
// the Rooms menu (`covered`), nor in Tug of War while its text rope draws (the
// CRT stream or VR on). Under band3's menus, and takes no input.

namespace band3::head_to_head::gauge {

class GaugeDialog : public rex::ui::ImGuiDialog {
public:
    using DrawerGetter = std::function<rex::ui::ImmediateDrawer*()>;
    // `drawer` makes the lettering's textures; `covered` says whether band3's
    // in-game menus are up
    GaugeDialog(rex::ui::ImGuiDrawer* imgui_drawer, DrawerGetter drawer, std::function<bool()> covered);
    ~GaugeDialog() override;

    // hidden while the launcher is up
    void set_hidden(bool hidden) { hidden_ = hidden; }

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    struct State;
    DrawerGetter drawer_;
    std::function<bool()> covered_;
    bool hidden_ = false;
    std::unique_ptr<State> state_;
};

}  // namespace band3::head_to_head::gauge
