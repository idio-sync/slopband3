#pragma once

// Where the pause menu's box goes on the 1280x720 page (pause_screen.cpp).

namespace band3::launcher::ui {

inline constexpr float kPauseItemPitch = 44;
inline constexpr float kPauseItemHeight = 42;
// from the box's top to its first item
inline constexpr float kPauseBoxHead = 40;
inline constexpr float kPauseHelpTop = 664;

constexpr float PauseBoxHeight(int items) { return kPauseBoxHead + kPauseItemPitch * float(items) + 22; }

// where RB3's own sits, for as many items as leave it clear of the help bar;
// with more the box moves up
constexpr float PauseBoxTop(int items) {
    const float highest = kPauseHelpTop - 16 - PauseBoxHeight(items);
    return highest < 220 ? highest : 220;
}

}
