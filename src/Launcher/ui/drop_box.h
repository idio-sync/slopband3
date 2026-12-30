#pragma once
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <imgui.h>
#include "box_layer.h"
#include "navigation.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Content/drop_runner.h"

// The question about a big folder dropped on the window (drop_runner.h's
// Pending), over whichever screen is up, in the launcher and in the game. It
// takes the input before that screen, which sees none while it's up.

namespace band3::launcher::ui {

class DropBox {
public:
    // Keeps to the question there is (none closes it). `use` adds the folders
    // to the settings, "" or why not; without it the runner does.
    using Use = std::function<std::string(const std::vector<std::filesystem::path>&)>;
    void Sync(std::optional<content::drop::Question> question, const Use& use = {});
    bool Up() const { return box_.Up(); }

    // before the screen under it is drawn: the box's input, then none is left
    void TakeInput(ImGuiIO& io, std::span<const NavPad> pads);
    // after it. Both in one frame, or neither
    void Draw(ImGuiIO& io, const Skin& skin);
    // Back, from a bind rather than a key
    void Back() { back_ = true; }

private:
    BoxLayer box_;
    ScreenInput input_;
    uint64_t shown_ = 0;
    bool back_ = false;
    // the frame's mouse, kept from the screen under it
    ImVec2 mouse_{};
    bool clicked_ = false;
    bool moved_ = false;
};

}
