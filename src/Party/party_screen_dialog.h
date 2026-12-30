#pragma once
#include <memory>
#include <rex/ui/imgui_dialog.h>

// The party queue drawn over the game (party_screen.h says when and what,
// src/Launcher/ui/party_board.h draws it), under band3's own menus and
// banners. It takes no input; moving the mouse puts the board away for a
// while, since the mouse still works the game's menus under it.

namespace band3::party_queue {

class PartyScreenDialog : public rex::ui::ImGuiDialog {
public:
    explicit PartyScreenDialog(rex::ui::ImGuiDrawer* imgui_drawer);
    ~PartyScreenDialog() override;

    // hidden while the launcher is up
    void set_hidden(bool hidden) { hidden_ = hidden; }

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    struct State;
    bool hidden_ = false;
    std::unique_ptr<State> state_;
};

}  // namespace band3::party_queue
