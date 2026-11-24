#pragma once
#include <functional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "motion.h"
#include "navigation.h"
#include "online_model.h"
#include "onscreen_keyboard.h"
#include "screen_kit.h"
#include "skin.h"

// The Liveless Rooms menu, as the pause menu is drawn (pause_screen.h): the
// pause container over the darkened game, YOUR CODE and the code large at its
// top (or what the connection is doing), then JOIN A FRIEND, LAN GAMES while
// LAN Play runs, CHECK PORT while online with a server that checks ports,
// RECONNECT while disconnected or failed, and CLOSE, and small lines with the
// server and its state and whether players reach this game's port. JOIN A
// FRIEND opens the on-screen keyboard in its code mode; Done asks for the
// code. LAN GAMES opens the list of band3 games heard on the LAN, a line on
// top saying whether others can join this game (LanShownLine), and A on one
// joins it; the pause menu's LAN Play opens the menu on that list. With Rooms
// off it's the LAN's menu: LAN PLAY on top, LAN GAMES and CLOSE. Driven by
// controllers, the keyboard and the mouse. What it shows comes from the host;
// it holds no networking of its own.

namespace band3::launcher::ui {

struct RoomsHost {
    // the client's status (rooms::GetStatus), and the port this game plays on
    std::function<rooms::Status()> status;
    std::function<int()> liveless_port;
    // a join by code, from the keyboard's Done: the host asks and shows a
    // banner, and closes the menu
    std::function<void(const std::string& code)> join;
    // RECONNECT: connects again now; an error, or empty
    std::function<std::string()> reconnect;
    // CHECK PORT: has the server check the game's port again; an error, or empty
    std::function<std::string()> check_port;
    // whether Rooms (liveless_rooms) and LAN Play (liveless) are on
    std::function<bool()> rooms_on;
    std::function<bool()> lan_on;
    // LAN Play's status (lan::GetStatus), for LAN GAMES' list
    std::function<lan::Status()> lan_status;
    // a host picked from the list, by its session: the host joins it and
    // shows a banner, and closes the menu, as for a code
    std::function<void(uint64_t session, const std::string& name)> lan_join;
    // LAN GAMES: takes the game online first if it isn't, so the LAN lists it
    // too (online::GoOnline); true once asked, for the list's top line
    std::function<bool()> go_online;
    // B and CLOSE: back where the menu was opened from
    std::function<void()> back;
};

class RoomsScreen {
public:
    RoomsScreen(Skin& skin, RoomsHost host);

    // shown again: the menu, its first item selected. `from_game`: opened
    // over the playing game, so the darkening fades in
    void Show(bool from_game);
    // shown again on LAN GAMES' list (the pause menu's LAN Play), where Back
    // closes the menu. `going_online`: the game was just asked to go online,
    // which the list's top line says while it's still offline, for up to
    // kGoingOnlineFor
    void ShowLan(bool from_game, bool going_online);
    static constexpr double kGoingOnlineFor = 30;
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // B or the pause bind: out of the keyboard or the LAN list, or back
    void Back();
    bool Typing() const { return typing_; }

private:
    void Handle(Action action);
    void HandleLan(Action action);
    // LAN GAMES' rows from the host's status, the selection following its host
    void RefreshLan();
    void Pick(RoomsItem item);
    void OpenLan();
    void PickLan(int row);
    void HandleTyping(OnScreenKeyboard::Result result);
    void DrawMenu(ImDrawList* dl, const Page& page, const ImGuiIO& io, const rooms::Status& status, bool rooms_on,
                  bool lan_on);
    void DrawLan(ImDrawList* dl, const Page& page, const ImGuiIO& io);
    void DrawKeyboard(ImDrawList* dl, const Page& page);
    // input from now on: the press that showed the menu or the keyboard isn't one
    void Restart();
    // a left click this frame, not the one that showed it
    bool Clicked() const;

    Skin& skin_;
    RoomsHost host_;
    PadActions pads_;
    int shown_frame_ = -1;
    // the last input was the keyboard's: its keys in the help bar
    bool keyboard_hints_ = false;
    std::vector<RoomsItem> items_;
    int selected_ = 0;
    Glide glide_;
    bool typing_ = false;
    OnScreenKeyboard keyboard_;
    // LAN GAMES' list showing, its rows this frame, the one selected (kept by
    // its session as hosts come and go) and the first one shown
    bool lan_ = false;
    std::vector<LanRow> lan_rows_;
    int lan_selected_ = 0;
    uint64_t lan_session_ = 0;
    int lan_first_ = 0;
    Glide lan_glide_;
    // the list's top line this frame; the list opened by itself (Back closes
    // the menu); until when (ImGui's time) offline reads as going online
    std::string lan_line_;
    bool lan_only_ = false;
    double going_online_until_ = -1;
    // why RECONNECT or CHECK PORT didn't go, until the port check changes
    std::string note_;
    rooms::PortCheck port_check_ = rooms::PortCheck::kNotChecked;
    double fade_start_ = -1;
};

}
