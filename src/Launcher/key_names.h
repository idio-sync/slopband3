#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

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

// The controller's keys (the registry's Input/Keybinds/Controller, keybind_a
// and the rest, Widget::kKeyList): keyboard keys pressed as a pad's buttons
// in the SDK's mnk_mode, each a list of chords. As the SDK's mnk driver reads
// one (rexruntime.dll, MnkInputDriver's bind check):
// - the list is split at commas, each piece trimmed of spaces; empty pieces
//   are skipped. "Semicolon,Space", "Shift+Down".
// - a chord is modifiers, each followed by '+', then a key's name for
//   ParseVirtualKey. The modifiers it knows are exactly "Shift", "Ctrl" or
//   "Control", and "Alt", case and all; at the first other one the rest,
//   '+' and all, is the key's name (which then names no key).
// - a chord is down when its key is and Shift, Control and Alt held are
//   exactly its modifiers: "Down" isn't down while Shift is held, and a chord
//   whose key is Shift itself never is.
// band3 writes the modifiers Ctrl, Shift and Alt, in that order, and the list
// without spaces, as the SDK's defaults are.

// the SDK's modifier bits
inline constexpr uint8_t kModShift = 1;
inline constexpr uint8_t kModCtrl = 2;
inline constexpr uint8_t kModAlt = 4;

struct KeyChord {
    uint8_t mods = 0;
    // the key's name as written (SdkKeyCode for its key)
    std::string key;
};

// a chord as the SDK reads it (unknown modifiers stay in the key's name)
KeyChord ParseKeyChord(std::string_view text);
// written as band3 writes it: "Shift+Down", "Ctrl+Alt+F1", "Space"
std::string FormatKeyChord(const KeyChord& chord);
// the same chord to the SDK: the same modifiers and key (SdkKeyCode, so
// Return is NumpadEnter, Ctrl is Control); a key it doesn't know only as the
// same text
bool SameKeyChord(const KeyChord& a, const KeyChord& b);
// a list's chords, trimmed, empty pieces left out
std::vector<std::string> SplitKeyList(std::string_view list);
// written back as the SDK's defaults are: "Semicolon,Space"
std::string JoinKeyList(const std::vector<std::string>& chords);
// as a player reads it: "Semicolon, Space"
std::string KeyListLabel(std::string_view list);
// `list` with `chord` taken out if it has it (every piece that's the same
// chord), else added at the end
std::string ToggleKeyChord(std::string_view list, std::string_view chord);

}
