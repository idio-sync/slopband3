#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "hub_model.h"
#include "motion.h"
#include "src/Launcher/game_data_check.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Net/deluxe_news.h"

// The launcher's first screen, after Rock Band 3's main menu: BAND3 over the
// menu (Play first, or Set Up Rock Band 3 first while there's no game to play)
// and a status card for the player: whether Rock Band 3 is found and where,
// Deluxe's version (and a newer one when there is one), how many songs,
// band3's build (and a newer nightly when there is one), the controllers plugged in, and the last song played. Start
// plays from here as from every launcher screen.

namespace band3::launcher::ui {

// a controller for the card's icons
struct HubController {
    std::optional<uint8_t> sub_type;
    // a MIDI drum kit or keyboard, whose kind says what it is
    bool midi_drums = false;
    bool midi_keys = false;
};

// a newer nightly, for the menu and the card
struct HubUpdate {
    std::string date;  // "2026-10-25"
    UpdateOffer offer = UpdateOffer::kPage;
    // why Get update only opens its page (WhyNoInstall), under the menu
    std::string why_not;
};

struct HubHost {
    std::function<void(HubItem)> pick;
    // the game data folder the game would start with, and whether it holds the game
    std::function<std::filesystem::path()> game_data_root;
    std::function<bool()> game_found;
    // what's wrong with it when it doesn't: a wrong default.xex gets its own card
    std::function<GameDataProblem()> game_problem;
    // false greys Play: an update was cut off and couldn't be undone
    std::function<bool()> play_ok;
    // what's plugged in, for the card
    std::function<std::vector<HubController>()> controllers;
    // where the score history is
    std::function<std::filesystem::path()> user_data_root;
    // the newer nightly, for its items and the card; nullopt for none
    std::function<std::optional<HubUpdate>()> update;
    // the Deluxe newer than one of this commit, for the card; nullopt for none
    std::function<std::optional<update::DeluxeNews>(std::string_view commit)> newer_deluxe;
};

class HubScreen {
public:
    HubScreen(Skin& skin, HubHost host);
    ~HubScreen();

    // shown again: the first item selected, and the press that showed it isn't one
    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    void ShowBox(Box box);
    // the box up now, to change as it's shown (an update's progress); null for none
    Box* CurrentBox() { return box_ ? &*box_ : nullptr; }
    void CloseBox() { box_.reset(); }
    // the commit of the Deluxe the game would start with; "" for none, or
    // until the card has read it
    std::string DeluxeCommit() const;

    // what the card reads off the disk, on a thread of its own
    struct Facts;

private:
    void Handle(Action action);
    void Pick(int index);
    void DrawCard(ImDrawList* dl, const Page& page, bool found);
    // the card's text, from `y` down; leaves `y` under it
    void DrawCardFacts(ImDrawList* dl, const Page& page, bool found, float x, float width, float& y);

    Skin& skin_;
    HubHost host_;
    ScreenInput input_;
    int selected_ = 0;
    // the selection bar, gliding to the item picked
    Glide glide_;
    std::optional<Box> box_;
    int box_frame_ = -1;
    std::shared_ptr<Facts> facts_;
    std::filesystem::path facts_root_;
    uint64_t facts_versions_ = 0;
    bool facts_started_ = false;
    std::vector<HubEntry> menu_;
    // this frame's host_.update
    std::optional<HubUpdate> update_;
};

}
