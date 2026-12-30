#pragma once
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <imgui.h>
#include "navigation.h"
#include "onscreen_keyboard.h"
#include "skin.h"

// A text the game asks for (a band's, a character's or a setlist's name;
// src/Hooks/keyboard_xam.h), over the dimmed game in the pause menu's look:
// the on-screen keyboard, which any controller, the mouse or a plugged-in
// keyboard types on. Done (Start, Enter) takes the text, Cancel (B, Escape)
// leaves things as they were.

namespace band3::launcher::ui {

struct TextEntry {
    // the game's words: what it's asking for, and a line on it (may be empty)
    std::string title;
    std::string description;
    // the text to start from
    std::string text;
    // that text is a suggestion: the first character typed replaces it
    bool selected = false;
    // the most characters it may have (0: no limit)
    size_t max_length = 0;
};

class TextEntryScreen {
public:
    // `finished`: the text, or nothing when it was given up
    TextEntryScreen(Skin& skin, std::function<void(const std::optional<std::string>&)> finished);

    void Show(TextEntry entry);
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // the pause bind: gives up
    void Back();

private:
    void Handle(OnScreenKeyboard::Result result);

    Skin& skin_;
    std::function<void(const std::optional<std::string>&)> finished_;
    TextEntry entry_;
    OnScreenKeyboard keyboard_;
    PadActions pads_;
    bool open_ = false;
    // the frame it showed in, whose keys were for what was under it
    int shown_frame_ = -1;
    double fade_start_ = -1;
    // the hints name keys: a keyboard was used last
    bool keyboard_hints_ = false;
};

}
