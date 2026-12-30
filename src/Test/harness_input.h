// The harness's keys, text and mouse on rexglue v0.11 (rexglue 0.11 port,
// Milestone D): SDL events pushed onto SDL's queue for band3's window, which
// the SDK's SDL UI driver hands to ImGui, its input system and band3's binds as
// it would a player's, whether or not the window has focus. Any thread; false
// when there's no window.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace band3::test::harness_input {

// whether band3 has its window yet
bool HasWindow();

// The window's size in pixels, nullopt with no window or while it's minimized
std::optional<std::pair<int, int>> PixelSize();

// Whether the window takes text now (SDL text input on, as a text field has it)
bool TakingText();

// a key down or up: SDL scancode and key code, shift held
bool Key(int scancode, uint32_t keycode, bool shift, bool down);
// a character typed, as SDL sends it after the key that made it
bool Text(char c);

// The pointer at (x, y) in window pixels; a click there; wheel notches
bool MouseMove(int32_t x, int32_t y);
bool MouseClick(int32_t x, int32_t y, bool right);
bool MouseWheel(int32_t x, int32_t y, int notches);

// Files (UTF-8 paths) dropped on the window in one go, as SDL tells of them.
// Only the events: nothing of the system's own drag and drop takes part.
bool DropFiles(const std::vector<std::string>& paths);

}  // namespace band3::test::harness_input
