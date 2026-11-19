// Checks the key binds' key names (src/Launcher/key_names.h): a key ImGui saw
// pressed, named as the SDK's VirtualKeyToString names it, and a name read
// back as its ParseVirtualKey reads it.

#include <doctest/doctest.h>
#include <imgui.h>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>
#include "src/Launcher/key_names.h"

using namespace band3::launcher;

TEST_CASE("a key pressed is named as the SDK names it") {
    CHECK(SdkKeyName(ImGuiKey_F6) == "F6");
    CHECK(SdkKeyName(ImGuiKey_F1) == "F1");
    CHECK(SdkKeyName(ImGuiKey_F24) == "F24");
    CHECK(SdkKeyName(ImGuiKey_A) == "A");
    CHECK(SdkKeyName(ImGuiKey_Z) == "Z");
    CHECK(SdkKeyName(ImGuiKey_0) == "0");
    CHECK(SdkKeyName(ImGuiKey_9) == "9");
    CHECK(SdkKeyName(ImGuiKey_Escape) == "Escape");
    CHECK(SdkKeyName(ImGuiKey_GraveAccent) == "Backtick");
    CHECK(SdkKeyName(ImGuiKey_LeftBracket) == "LBracket");
    CHECK(SdkKeyName(ImGuiKey_RightBracket) == "RBracket");
    CHECK(SdkKeyName(ImGuiKey_Equal) == "Plus");
    CHECK(SdkKeyName(ImGuiKey_Minus) == "Minus");
    CHECK(SdkKeyName(ImGuiKey_Apostrophe) == "Quote");
    CHECK(SdkKeyName(ImGuiKey_Semicolon) == "Semicolon");
    CHECK(SdkKeyName(ImGuiKey_Backslash) == "Backslash");
    CHECK(SdkKeyName(ImGuiKey_Enter) == "Return");
    CHECK(SdkKeyName(ImGuiKey_Space) == "Space");
    CHECK(SdkKeyName(ImGuiKey_Backspace) == "Backspace");
    CHECK(SdkKeyName(ImGuiKey_LeftArrow) == "Left");
    CHECK(SdkKeyName(ImGuiKey_DownArrow) == "Down");
    CHECK(SdkKeyName(ImGuiKey_PageDown) == "PageDown");
    CHECK(SdkKeyName(ImGuiKey_PrintScreen) == "PrintScreen");
    CHECK(SdkKeyName(ImGuiKey_ScrollLock) == "ScrollLock");
    CHECK(SdkKeyName(ImGuiKey_Keypad0) == "Numpad0");
    CHECK(SdkKeyName(ImGuiKey_Keypad9) == "Numpad9");
    CHECK(SdkKeyName(ImGuiKey_KeypadAdd) == "NumpadPlus");
    CHECK(SdkKeyName(ImGuiKey_KeypadMultiply) == "NumpadStar");
}

TEST_CASE("left and right modifiers are one key to the SDK, and the keypad's Enter is Return") {
    CHECK(SdkKeyName(ImGuiKey_LeftShift) == "Shift");
    CHECK(SdkKeyName(ImGuiKey_RightShift) == "Shift");
    CHECK(SdkKeyName(ImGuiKey_LeftCtrl) == "Control");
    CHECK(SdkKeyName(ImGuiKey_RightCtrl) == "Control");
    CHECK(SdkKeyName(ImGuiKey_LeftAlt) == "Alt");
    CHECK(SdkKeyName(ImGuiKey_RightAlt) == "Alt");
    CHECK(SdkKeyName(ImGuiKey_KeypadEnter) == "Return");
}

TEST_CASE("a key the SDK can't name has no name: capture waits for another") {
    CHECK(SdkKeyName(ImGuiKey_None).empty());
    CHECK(SdkKeyName(ImGuiKey_LeftSuper).empty());
    CHECK(SdkKeyName(ImGuiKey_Menu).empty());
    CHECK(SdkKeyName(ImGuiKey_KeypadDecimal).empty());
    CHECK(SdkKeyName(ImGuiKey_KeypadEqual).empty());
    CHECK(SdkKeyName(ImGuiKey_Oem102).empty());
    CHECK(SdkKeyName(ImGuiKey_AppBack).empty());
    // a pad's buttons and the mouse's: a click cancels instead
    CHECK(SdkKeyName(ImGuiKey_GamepadFaceDown).empty());
    CHECK(SdkKeyName(ImGuiKey_GamepadFaceRight).empty());
    CHECK(SdkKeyName(ImGuiKey_MouseLeft).empty());
    CHECK(SdkKeyName(ImGuiKey_MouseWheelY).empty());
    CHECK(SdkKeyName(ImGuiKey(ImGuiMod_Ctrl)).empty());
}

TEST_CASE("every key named reads back as a key, and names read as the SDK reads them") {
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; k++) {
        const std::string_view name = SdkKeyName(ImGuiKey(k));
        if (!name.empty()) CHECK_MESSAGE(SdkKeyCode(name) != 0, name);
    }
    CHECK(SdkKeyCode("F6") == 0x75);
    CHECK(SdkKeyCode("Escape") == 0x1B);
    CHECK(SdkKeyCode("Backtick") == 0xC0);
    // two names, one key
    CHECK(SdkKeyCode("Return") == SdkKeyCode("NumpadEnter"));
    CHECK(SdkKeyCode("LMB") == 0x01);
    CHECK(SdkKeyCode("") == 0);
    CHECK(SdkKeyCode("Banana") == 0);
}

TEST_CASE("a controller key's chord reads as the SDK's mnk driver reads it") {
    CHECK(ParseKeyChord("Space").mods == 0);
    CHECK(ParseKeyChord("Space").key == "Space");
    CHECK(ParseKeyChord("Shift+Down").mods == kModShift);
    CHECK(ParseKeyChord("Shift+Down").key == "Down");
    // Ctrl and Control are one, and modifiers stack in any order
    CHECK(ParseKeyChord("Ctrl+X").mods == kModCtrl);
    CHECK(ParseKeyChord("Control+X").mods == kModCtrl);
    const KeyChord three = ParseKeyChord("Alt+Shift+Ctrl+F1");
    CHECK(three.mods == (kModAlt | kModShift | kModCtrl));
    CHECK(three.key == "F1");
    // spaces round the chord go, as the SDK trims each piece
    CHECK(ParseKeyChord("  Shift+Up ").key == "Up");
    // a modifier it doesn't know (or spelt otherwise) ends them: the rest is
    // the key's name, which names no key
    CHECK(ParseKeyChord("shift+Up").mods == 0);
    CHECK(ParseKeyChord("shift+Up").key == "shift+Up");
    CHECK(ParseKeyChord("Win+Up").key == "Win+Up");
    CHECK(ParseKeyChord("Shift+Meta+Up").mods == kModShift);
    CHECK(ParseKeyChord("Shift+Meta+Up").key == "Meta+Up");
    // nor does a '+' at the start, and a modifier with nothing after has no key
    CHECK(ParseKeyChord("+Up").key == "+Up");
    CHECK(ParseKeyChord("Shift+").mods == kModShift);
    CHECK(ParseKeyChord("Shift+").key.empty());
    // a modifier alone is a key
    CHECK(ParseKeyChord("Shift").mods == 0);
    CHECK(ParseKeyChord("Shift").key == "Shift");
}

TEST_CASE("a chord is written Ctrl, Shift, Alt, then the key") {
    CHECK(FormatKeyChord(KeyChord{.key = "Space"}) == "Space");
    CHECK(FormatKeyChord(KeyChord{.mods = kModShift, .key = "Down"}) == "Shift+Down");
    CHECK(FormatKeyChord(KeyChord{.mods = kModAlt | kModShift | kModCtrl, .key = "F1"}) == "Ctrl+Shift+Alt+F1");
    // and reads back as itself
    for (const char* text : {"Shift+Down", "Ctrl+Alt+Quote", "Ctrl+Shift+Alt+F1", "Semicolon"}) {
        CHECK(FormatKeyChord(ParseKeyChord(text)) == text);
    }
}

TEST_CASE("two chords are the same to the SDK by modifiers and key, not spelling") {
    CHECK(SameKeyChord(ParseKeyChord("Shift+Up"), ParseKeyChord("Shift+Up")));
    CHECK(SameKeyChord(ParseKeyChord("Ctrl+X"), ParseKeyChord("Control+X")));
    CHECK(SameKeyChord(ParseKeyChord("Return"), ParseKeyChord("NumpadEnter")));
    CHECK(SameKeyChord(ParseKeyChord("Alt+Shift+A"), ParseKeyChord("Shift+Alt+A")));
    CHECK_FALSE(SameKeyChord(ParseKeyChord("Up"), ParseKeyChord("Shift+Up")));
    CHECK_FALSE(SameKeyChord(ParseKeyChord("Shift+Up"), ParseKeyChord("Shift+Down")));
    // unknown keys only by their text
    CHECK(SameKeyChord(ParseKeyChord("Banana"), ParseKeyChord("Banana")));
    CHECK_FALSE(SameKeyChord(ParseKeyChord("Banana"), ParseKeyChord("Apple")));
}

TEST_CASE("a controller key's list splits at commas, and is written as the SDK's defaults are") {
    CHECK(SplitKeyList("Semicolon,Space") == std::vector<std::string>{"Semicolon", "Space"});
    CHECK(SplitKeyList(" Semicolon , Space ,, ") == std::vector<std::string>{"Semicolon", "Space"});
    CHECK(SplitKeyList("").empty());
    CHECK(SplitKeyList(" , ").empty());
    CHECK(SplitKeyList("Shift+Down") == std::vector<std::string>{"Shift+Down"});
    CHECK(JoinKeyList({"Semicolon", "Space"}) == "Semicolon,Space");
    CHECK(JoinKeyList({}).empty());
    CHECK(KeyListLabel("Semicolon,Space") == "Semicolon, Space");
    CHECK(KeyListLabel("X , Return") == "X, Return");
    CHECK(KeyListLabel("").empty());
}

TEST_CASE("a chord pressed comes out of the list if it's there and goes in at the end if not") {
    CHECK(ToggleKeyChord("Semicolon,Space", "Return") == "Semicolon,Space,Return");
    CHECK(ToggleKeyChord("Semicolon,Space", "Semicolon") == "Space");
    CHECK(ToggleKeyChord("Space", "Space").empty());
    CHECK(ToggleKeyChord("", "Shift+Up") == "Shift+Up");
    // the modifiers count: Shift+Up isn't Up
    CHECK(ToggleKeyChord("Up", "Shift+Up") == "Up,Shift+Up");
    CHECK(ToggleKeyChord("Up,Shift+Up", "Shift+Up") == "Up");
    // by the key, not its spelling, and every copy goes
    CHECK(ToggleKeyChord("Control+X,Return", "Ctrl+X") == "Return");
    CHECK(ToggleKeyChord("NumpadEnter,Space,Return", "Return") == "Space");
    // the rest is written back trimmed, without spaces
    CHECK(ToggleKeyChord("Semicolon, Space", "Tab") == "Semicolon,Space,Tab");
}
