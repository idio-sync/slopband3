#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "board.h"
#include "box_layer.h"
#include "screen_kit.h"
#include "skin.h"

// Setup's last step: what the game will play with, each of which can still be
// changed, the way to more songs, and Play.

namespace band3::launcher::ui {

struct ReadyRow {
    std::string name;    // "Version"
    std::string value;   // "Title Update 5"
    std::string action;  // "Change"
    std::function<void()> pick;
};

struct ReadyHost {
    // read as the screen is shown, not every frame
    std::function<std::vector<ReadyRow>()> rows;
    // what went wrong on the way here; "" for nothing
    std::function<std::string()> problem;
    std::function<void()> play;
    std::function<void()> menu;
    std::function<std::optional<SetupSteps>()> steps;
};

class ReadyScreen {
public:
    ReadyScreen(Skin& skin, ReadyHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // the rows read again, the card picked left as it is
    void Reread();
    void ShowBox(Box box) { box_.Show(std::move(box)); }
    Box* CurrentBox() { return box_.Current(); }
    void CloseBox() { box_.Close(); }

private:
    std::vector<Card> Cards() const;
    void Handle(Action action);
    void Activate(int card);

    Skin& skin_;
    ReadyHost host_;
    ScreenInput input_;
    Board board_;
    BoxLayer box_;
    std::vector<ReadyRow> rows_;
    std::string problem_;
};

}
