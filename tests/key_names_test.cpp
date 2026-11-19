// Checks the key binds' key names (src/Launcher/key_names.h): a key ImGui saw
// pressed, named as the SDK's VirtualKeyToString names it, and a name read
// back as its ParseVirtualKey reads it.

#include <doctest/doctest.h>
#include <imgui.h>
#include <ostream>
#include <string>
#include <string_view>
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
