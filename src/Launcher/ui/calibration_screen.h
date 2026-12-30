#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "motion.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Game/calibration_presets.h"
#include "text_entry_screen.h"

// The pause menu's Calibration screen, laid out as the Party mode items one:
// the game's audio and video lag now at the top, the presets saved
// (src/Game/calibration_presets.h) with their numbers, and Save this
// calibration, which asks for a name. A on a preset opens a box to use,
// update, rename or delete it; the panel says what it was saved with. During
// a song a preset picked waits until it's over.

namespace band3::launcher::ui {

struct CalibrationHost {
    // the game's calibration, and the preset waiting
    std::function<calibration::Game()> game;
    // what the game plays through now
    std::function<calibration::Setup()> setup;
    std::function<const calibration::Store&()> presets;
    // "" or why the presets couldn't be saved
    std::function<std::string(calibration::Store)> save;
    std::function<void(const calibration::Preset&)> use;
    // the preset waiting isn't wanted any more, or has another name
    std::function<void()> cancel;
    std::function<void(const std::string& from, const std::string& to)> renamed;
    std::function<void()> back;
};

class CalibrationScreen {
public:
    CalibrationScreen(Skin& skin, CalibrationHost host);

    // on the preset that goes with this setup, else the one in use
    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // B or Escape, from elsewhere (the pause menu's bind when it isn't Escape)
    void Back();

private:
    void Handle(Action action);
    // the rows are the presets, then Save this calibration
    void Activate(size_t row);
    void OpenPreset(size_t index);
    void SaveCurrent();
    void Update(size_t index);
    void Rename(size_t index);
    void Delete(size_t index);
    // asks for a name, asking again while it won't do; `except` may keep its own
    void AskName(std::string title, std::string text, bool suggested, std::optional<size_t> except,
                 std::function<void(const std::string&)> named);
    // whether the game's numbers can be saved now; a box says why not
    bool CanRead();
    // saves, or shows why it couldn't
    bool Commit(calibration::Store next);
    void Tell(std::string title, std::string line);
    void ShowBox(Box box);
    void DrawPanel(ImDrawList* dl, const Page& page);

    Skin& skin_;
    CalibrationHost host_;
    ScreenInput input_;
    // the frame's
    calibration::Game game_;
    calibration::Setup setup_;
    int selected_ = 0;
    Glide glide_;
    float scroll_ = 0;
    bool reveal_ = false;
    std::optional<Box> box_;
    int box_frame_ = -1;
    TextEntryScreen text_;
    // while a name is typed: what's done with it, or with none
    std::function<void(const std::optional<std::string>&)> naming_;
};

}
