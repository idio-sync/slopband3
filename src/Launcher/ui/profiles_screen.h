#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "navigation.h"
#include "onscreen_keyboard.h"
#include "skin.h"
#include "src/Content/profiles.h"

// The profiles over the game (src/Content/profiles.h), in the pause menu's
// look: the sign-in screen the game asks for (Sign In in a player's
// overshell, XShowSigninUI), and the pause menu's Profiles.
//
// A 360's sign-in screen doesn't know which controller asked for it: the
// profile goes to the controller that picks it. So here: each controller's
// input is read on its own, and a pick signs the profile in on the
// controller that made it (one without a profile; a signed-in player picking
// is told to use the controller they're signing in). The keyboard and the
// mouse pick for the first controller without a profile. Shown for one
// player (the pause menu's Switch or Sign In), any controller picks for them.
//
// The game asks when a player without a profile needs one, as to go online.
// Its box also lists the profiles signed in on other controllers: one whose
// player has backed out of the band moves to the controller that picks it, as
// signing it out in the Profiles first would; one whose player is in the band
// is dimmed, since taking it would drop that player.

namespace band3::launcher::ui {

struct ProfilesHost {
    std::function<profiles::Store()> store;
    std::function<std::optional<profiles::Profile>(int pad)> on_pad;
    // each "" or why not
    std::function<std::string(int pad, uint64_t xuid)> sign_in;
    // signs in on `pad` a profile another pad has, signing it out there
    std::function<std::string(int pad, uint64_t xuid)> move;
    // whether a pad's player was in the band as the game asked for the
    // sign-in screen
    std::function<bool(int pad)> playing;
    std::function<std::string(int pad)> sign_out;
    std::function<std::string(const std::string& name, uint64_t* xuid)> create;
    // profiles don't change during a song
    std::function<bool()> in_song;
    // closed: the sign-in screen back to the game, the Profiles back to the
    // pause menu; `changed`: a sign-in or out was made
    std::function<void(bool changed)> closed;
};

class ProfilesScreen {
public:
    ProfilesScreen(Skin& skin, ProfilesHost host);

    // the sign-in screen the game asked for, over the game
    void ShowSignIn();
    // the pause menu's Profiles
    void ShowPlayers();
    // `pads` and `pad_users` side by side: each controller's reading and the
    // player (0-3) it is
    void Draw(ImGuiIO& io, std::span<const NavPad> pads, std::span<const int> pad_users);
    // B or the pause bind
    void Back();

private:
    enum class Mode { kSignIn, kPlayers, kPlayer, kName };

    void OpenSignIn(std::optional<int> pad);
    void OpenPlayers();
    void OpenPlayer(int pad);
    void OpenName(int pad);
    // an action from `pad` (-1: the keyboard or the mouse)
    void Act(int pad, Action action);
    void Picked(int pad, int choice);
    void Close();
    void Typed(OnScreenKeyboard::Result result);
    // who the keyboard and the mouse pick for
    int KeyboardPad() const;
    bool Signed(int pad) const;
    void Restart();

    Skin& skin_;
    ProfilesHost host_;
    // where it was opened from: the game's Sign In, or the pause menu
    bool from_game_ = false;
    Mode mode_ = Mode::kSignIn;
    std::optional<Box> box_;
    // a profile in the sign-in box: one signed in on no pad; or, in the box
    // the game asked for, one on a pad whose player isn't in the band (picking
    // it moves it) or is (dimmed: picking it says why it can't)
    struct Choice {
        uint64_t xuid = 0;
        std::string name;
        // the pad that has it, -1 for none
        int held_by = -1;
        bool playing = false;
    };
    // the sign-in box's profiles, its choices in order
    std::vector<Choice> choices_;
    // the player the sign-in box is for, when it's for one
    std::optional<int> target_;
    // the player the Player box and New Profile are for
    int pad_ = -1;
    bool changed_ = false;
    std::array<PadActions, profiles::kPads> pad_actions_{};
    OnScreenKeyboard keyboard_;
    bool keyboard_hints_ = false;
    int shown_frame_ = -1;
    double fade_start_ = -1;
};

}  // namespace band3::launcher::ui
