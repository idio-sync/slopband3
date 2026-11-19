// Checks a key bind's row waiting for a key (src/Launcher/key_capture.h): the
// key it takes from those pressed, how long the binds are kept from keys, and
// which presses the guard swallows.

#include <doctest/doctest.h>
#include <imgui.h>
#include <ostream>
#include <string_view>
#include <vector>
#include "src/Launcher/key_capture.h"

using namespace band3::launcher;

TEST_CASE("the row takes the first key pressed that the SDK can name") {
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{}).empty());
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_F6}) == "F6");
    // Escape is a key like any other here
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_Escape}) == "Escape");
    // the Windows key and a mouse button aren't keys it can bind: it waits on
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_LeftSuper}).empty());
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_MouseLeft}).empty());
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_GamepadFaceDown}).empty());
    // past one it can't name, to one it can
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_LeftSuper, ImGuiKey_GraveAccent}) == "Backtick");
    // either Shift is the SDK's one Shift
    CHECK(CapturedKeyName(std::vector<ImGuiKey>{ImGuiKey_RightShift}) == "Shift");
}

TEST_CASE("the binds are kept from keys while a row waits, and a frame after it last did") {
    EndKeyCapture();
    CHECK_FALSE(KeyCaptureActive(10));
    NoteKeyCapture(10);
    CHECK(KeyCaptureActive(10));
    // the window's keys come between frames: the next frame's too
    CHECK(KeyCaptureActive(11));
    // a screen that stopped drawing (another view took over) lets go
    CHECK_FALSE(KeyCaptureActive(12));
    NoteKeyCapture(12);
    EndKeyCapture();
    CHECK_FALSE(KeyCaptureActive(12));
    CHECK_FALSE(KeyCaptureActive(0));
}

TEST_CASE("the guard swallows presses while a row waits, and the taken key's repeats until it's up") {
    BindGuard guard;
    constexpr uint16_t kEscape = 0x1B, kF6 = 0x75;
    CHECK_FALSE(guard.Down(kF6, false));
    // the press the row takes
    CHECK(guard.Down(kEscape, true));
    // held: its repeats once the row has it don't press the pause menu's bind
    CHECK(guard.Down(kEscape, false));
    CHECK(guard.Down(kEscape, false));
    // other keys aren't held up
    CHECK_FALSE(guard.Down(kF6, false));
    guard.Up(kEscape);
    CHECK_FALSE(guard.Down(kEscape, false));
    // a key coming up that was never taken is nothing
    guard.Up(kF6);
    CHECK_FALSE(guard.Down(kF6, false));
}
