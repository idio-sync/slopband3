// Checks a key bind's row waiting for a key (src/Launcher/key_capture.h): the
// key it takes from those pressed, how long the binds are kept from keys, and
// which presses the guard swallows.

#include <doctest/doctest.h>
#include <imgui.h>
#include <ostream>
#include <string_view>
#include <vector>
#include "src/Launcher/fullscreen_key.h"
#include "src/Launcher/key_capture.h"
#include "src/Launcher/key_names.h"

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

TEST_CASE("a controller key's row takes the key pressed with the modifiers held, not a modifier alone") {
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{}, 0).empty());
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_Space}, 0) == "Space");
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_DownArrow}, kModShift) == "Shift+Down");
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_F1}, kModAlt | kModCtrl) == "Ctrl+Alt+F1");
    // Shift, Control and Alt pressed are the chord's modifiers, not its key: it waits on
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_LeftShift}, kModShift).empty());
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_RightCtrl}, kModCtrl).empty());
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_LeftAlt}, kModAlt).empty());
    // pressed in the same frame as the key, the modifier's skipped for it
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_LeftShift, ImGuiKey_UpArrow}, kModShift) == "Shift+Up");
    // keys it can't name are skipped too
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_LeftSuper}, 0).empty());
    CHECK(CapturedKeyChord(std::vector<ImGuiKey>{ImGuiKey_LeftSuper, ImGuiKey_Escape}, 0) == "Escape");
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
    CHECK_FALSE(guard.Down(kF6, false, false));
    // the press the row takes
    CHECK(guard.Down(kEscape, false, true));
    // held: its repeats once the row has it don't press the pause menu's bind
    CHECK(guard.Down(kEscape, true, false));
    CHECK(guard.Down(kEscape, true, false));
    // other keys aren't held up, nor their repeats
    CHECK_FALSE(guard.Down(kF6, false, false));
    CHECK_FALSE(guard.Down(kF6, true, false));
    guard.Up(kEscape);
    CHECK_FALSE(guard.Down(kEscape, false, false));
    CHECK_FALSE(guard.Down(kEscape, true, false));
    // a key coming up that was never taken is nothing
    guard.Up(kF6);
    CHECK_FALSE(guard.Down(kF6, false, false));
}

TEST_CASE("a key whose coming up the guard missed is the binds' again on its next press") {
    BindGuard guard;
    constexpr uint16_t kAlt = 0x12, kTab = 0x09;
    // Alt+Tab while a row waits: Alt taken, and it comes up in another window
    CHECK(guard.Down(kAlt, false, true));
    // back, the wait over: Alt pressed afresh is Alt's, and its repeats too
    CHECK_FALSE(guard.Down(kAlt, false, false));
    CHECK_FALSE(guard.Down(kAlt, true, false));
    // while a row waits, a fresh press is still taken
    CHECK(guard.Down(kTab, false, true));
    CHECK(guard.Down(kTab, false, true));
    // losing focus lets go of every key it took
    guard.Clear();
    CHECK_FALSE(guard.Down(kTab, true, false));
}

TEST_CASE("Alt+Enter switches fullscreen once a press, and its Enter reaches nothing else") {
    FullscreenKey key;
    constexpr uint16_t kReturn = 0x0D, kAlt = 0x12, kF4 = 0x73;
    const auto down = [&](uint16_t vk, bool repeat, bool alt) {
        return key.Down(vk, repeat, false, false, alt, false, false);
    };
    CHECK_FALSE(down(kAlt, false, true).consume);
    auto press = down(kReturn, false, true);
    CHECK(press.toggle);
    CHECK(press.consume);
    // held: taken, without switching again, with Alt let go first too
    press = down(kReturn, true, true);
    CHECK_FALSE(press.toggle);
    CHECK(press.consume);
    press = down(kReturn, true, false);
    CHECK_FALSE(press.toggle);
    CHECK(press.consume);
    key.Up(kReturn);
    // pressed again, it switches back
    CHECK(down(kReturn, false, true).toggle);
    key.Up(kReturn);
    // Enter alone, Enter held before Alt, and Alt with another key are left alone
    for (const auto& other : {down(kReturn, false, false), down(kReturn, true, true), down(kF4, false, true)}) {
        CHECK_FALSE(other.toggle);
        CHECK_FALSE(other.consume);
    }
}

TEST_CASE("Alt+Enter with another modifier, or while a row waits for a key, isn't the fullscreen switch") {
    FullscreenKey key;
    constexpr uint16_t kReturn = 0x0D;
    for (const auto& press : {key.Down(kReturn, false, true, false, true, false, false),
                              key.Down(kReturn, false, false, true, true, false, false),
                              key.Down(kReturn, false, false, false, true, true, false),
                              key.Down(kReturn, false, false, false, true, false, true)}) {
        CHECK_FALSE(press.toggle);
        CHECK_FALSE(press.consume);
    }
}
