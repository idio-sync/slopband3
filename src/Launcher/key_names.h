#pragma once
#include <cstdint>
#include <string_view>

// ImGui's key, declared as imgui.h declares it ahead
enum ImGuiKey : int;

// The key binds' values (the registry's Keybinds, Widget::kKey): keys named as
// the SDK names them (rex/ui/keybinds.h), so its ParseVirtualKey reads back
// what band3 writes. Pure, without the SDK: its names are copied here from
// rexruntime.dll (the table ParseVirtualKey and VirtualKeyToString share, and
// the one its window turns Windows keys into ImGui's with).

namespace band3::launcher {

// The SDK's name for a key ImGui saw pressed: what VirtualKeyToString gives for
// the Windows key the SDK's window turns into it. "F6", "A", "Backtick",
// "Return". Left and right Shift, Ctrl and Alt are one key each to the SDK
// ("Shift", "Control", "Alt"), and the keypad's Enter is Return. Empty for a
// key the SDK has no name for (the Windows and menu keys, the keypad's decimal
// point and =), and for the mouse's and a pad's buttons.
std::string_view SdkKeyName(ImGuiKey key);

// The Windows virtual key a name stands for, as ParseVirtualKey reads it, to
// tell two binds on one key; 0 for a name it doesn't know. Return and
// NumpadEnter are both 0x0D.
uint16_t SdkKeyCode(std::string_view name);

}
