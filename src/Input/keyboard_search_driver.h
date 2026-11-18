#pragma once
#include <optional>
#include "src/Input/keyboard_search.h"

// Typing to search the song list (keyboard_search.h): a listener on the
// window's keys (rexglue v0.11's UI events) that takes the keys that type
// there before band3's binds see them, and queues what they send for the game
// thread (Hooks/keyboard_search.cpp).

namespace rex::ui {
class IUISystem;
}

namespace band3::input {

// UI thread: start before band3's binds (so this sees keys first); stop before
// the UI system goes
void StartKeyboardSearch(rex::ui::IUISystem& ui);
void StopKeyboardSearch();

// Game thread, each frame: what the keyboard does now, and the next key to
// send the game, if any. The window reads the mode as each key goes down.
void SetKeyboardSearchMode(keyboard_search::Mode mode);
std::optional<keyboard_search::Key> TakeKeyboardSearchKey();

// UI thread: the test harness's `type` hands the window keys while it doesn't
// have focus; they count as a focused window's while this is on
void TypeAsFocused(bool on);

}
