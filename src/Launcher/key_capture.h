#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// ImGui's key, declared as imgui.h declares it ahead
enum ImGuiKey : int;

// A key bind's row waiting for a key (Widget::kKey, ui::SettingsScreen): the
// key pressed is the row's new key, and nothing else's. The screen reads it
// from ImGui; the window's key press reaches ImGui first and the app's binds
// after (rex::ui::ProcessKeyEvent, ReXApp's listener at z-order 0, under
// ImGui's 64), so Band3App's guard between them swallows each press while a
// row waits, and the game holds no input while band3's settings are open.
// UI thread only.

namespace band3::launcher {

// the screen waits for a key in ImGui's frame `frame` (ImGui::GetFrameCount)
void NoteKeyCapture(int frame);
// the wait is over (a key taken, or cancelled)
void EndKeyCapture();
// a row waited for a key in this frame or the one before: a screen that stops
// drawing while it waits (another view took over) lets go by itself
bool KeyCaptureActive(int frame);

// The first of the keys pressed this frame the SDK has a name for: what a key
// bind's row takes. Empty when none has one (the Windows keys, a mouse
// button), and the row waits on.
std::string_view CapturedKeyName(std::span<const ImGuiKey> pressed);

// A controller key's row (Widget::kKeyList) takes a chord: the first key
// pressed this frame the SDK can name, other than Shift, Control and Alt, with
// the modifiers held (key_names.h's kMod* bits) written before it, as
// FormatKeyChord writes it: "Shift+Down". Empty while only modifiers (or keys
// it can't name) are pressed: it waits on, as a chord of a modifier alone
// never presses (key_names.h).
std::string CapturedKeyChord(std::span<const ImGuiKey> pressed, uint8_t mods);

// Which key presses the guard swallows: every one while a row waits, and the
// repeats of one it swallowed until that key comes up, so holding the key a
// row took doesn't then press its bind. Only repeats: a fresh press of a key
// it took is the key's again (its coming up may have gone to another window,
// Alt+Tab's Alt), as is every key once the window loses focus.
class BindGuard {
public:
    // a key went down (`repeat`: it already was): true to swallow it
    bool Down(uint16_t virtual_key, bool repeat, bool capturing);
    void Up(uint16_t virtual_key);
    // the window lost focus: no key it took is held any more
    void Clear() { held_.clear(); }

private:
    std::vector<uint16_t> held_;
};

}
