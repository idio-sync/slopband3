#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "board.h"
#include "screen_kit.h"
#include "setup_model.h"
#include "skin.h"

// Setup's step for a player with no instrument plugged in: what they play
// guitar with, a gamepad (its frets on the face or the shoulder buttons) or the
// keyboard, and whether band3 strums for them. Each one shows its frets'
// buttons. Nothing changes until Continue.

namespace band3::launcher::ui {

struct PlayWithHost {
    SettingReader settings;
    // a setting's value as a player reads it: "LB / L1", "1, Space"
    std::function<std::string(std::string_view setting, const std::string& value)> label;
    std::function<bool()> gamepad;  // one is plugged in
    std::function<bool()> first;    // setup is asking, and nothing's been chosen yet
    // Continue: these settings, saved, then setup's next step
    std::function<void(const std::vector<std::pair<std::string, std::string>>&)> done;
    std::function<void()> back;
    std::function<std::string()> back_label;
    std::function<std::optional<SetupSteps>()> steps;
};

class PlayWithScreen {
public:
    PlayWithScreen(Skin& skin, PlayWithHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);

private:
    std::vector<Card> Cards() const;
    void Handle(Action action);
    void Activate(const std::string& id);
    void Continue();

    Skin& skin_;
    PlayWithHost host_;
    ScreenInput input_;
    Board board_;
    PlayWith chosen_ = PlayWith::kFaceButtons;
    bool auto_strum_ = false;
};

}
