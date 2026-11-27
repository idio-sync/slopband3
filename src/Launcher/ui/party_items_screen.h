#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "motion.h"
#include "screen_kit.h"
#include "skin.h"

// The Party mode items screen, laid out as the Characters screen: the party
// mode switch (party_mode) at the top, then the menu items party mode can hide
// (src/Game/party_mode.h) under a band for each place they're in, each hidden
// or shown while party mode is on (party_hidden_items), and a row that puts
// the default list back. A turns a row over at once, and saves; the panel says
// what the item is and when a change shows.

namespace band3::launcher::ui {

struct PartyItemsHost {
    // party_mode, as set now, and setting it (which saves)
    std::function<bool()> on;
    std::function<void(bool)> set_on;
    // party_hidden_items, as set now, and setting it (which saves)
    std::function<std::string()> list;
    std::function<void(const std::string&)> set_list;
    std::function<void()> back;
    // B's name in the help bar ("Back" without one)
    std::function<std::string()> back_label;
    // Start: the launcher plays; none in game
    std::function<void()> play;
};

class PartyItemsScreen {
public:
    PartyItemsScreen(Skin& skin, PartyItemsHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game);
    // B or Escape, from elsewhere (the pause menu's bind when it isn't Escape)
    void Back() { Handle(Action::kBack); }

    // the places, in the screen's order, as Item::where names them
    static constexpr std::string_view kPlaces[] = {"Main menu", "Play Now", "Overshell", "Song pause"};

private:
    struct Row {
        enum Kind { kSwitch, kBand, kItem, kDefaults } kind;
        std::string label;
        // kItem: the item's id
        std::string_view id;
        // kBand: how many of its items are hidden, of how many
        std::string right;
    };
    static bool Pickable(Row::Kind kind) { return kind != Row::kBand; }
    std::vector<Row> Rows() const;
    bool Hidden(std::string_view id) const;
    void Handle(Action action);
    void Activate(const Row& row);
    void ShowBox(Box box);
    void DrawPanel(ImDrawList* dl, const Page& page, const Row* row);

    Skin& skin_;
    PartyItemsHost host_;
    ScreenInput input_;
    int selected_ = 0;
    Glide glide_;
    float scroll_ = 0;
    bool reveal_ = false;
    std::optional<Box> box_;
    int box_frame_ = -1;
    bool over_game_ = false;
};

}
