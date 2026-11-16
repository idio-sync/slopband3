#pragma once
#include <cstdint>
#include <string>
#include <rex/ui/imgui_dialog.h>

namespace band3::discord_join {

// Discord's Ask to Join, over the game (discord.h): "<name> wants to join your
// band" with Accept and Decline, one request at a time, gone when its request
// runs out; "Going online..." while an accept takes the game online; and for
// a moment what just happened (a friend joining, a join on its way, why one
// couldn't go). Shows itself; nothing to open.
//
// While a request shows it takes the controllers, as the Rooms panel does
// (liveless_rooms_panel.h): d-pad and A move and press, B declines, and the
// game reads a neutral pad (the SDK's UI input blocker). Otherwise it takes
// no input.
class JoinDialog : public rex::ui::ImGuiDialog {
public:
    explicit JoinDialog(rex::ui::ImGuiDrawer* imgui_drawer) : rex::ui::ImGuiDialog(imgui_drawer) {}

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    void TakePad(ImGuiIO& io, const std::string& user_id);
    void ReleasePad(ImGuiIO& io);

    // the request showing, to focus the window when a new one comes up
    std::string shown_user_;
    // an answer sent, until the worker takes the request off the queue
    std::string answered_user_;

    bool pad_taken_ = false;
    int config_flags_added_ = 0;
    int backend_flags_added_ = 0;
    uint16_t pad_buttons_ = 0;
    // buttons held when the dialog took the pads, left out until let go, so a
    // button held in the game doesn't answer the request
    uint16_t pad_ignored_ = 0;
};

}  // namespace band3::discord_join
