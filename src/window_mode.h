#pragma once

// band3's window on rexglue v0.11, for what its UI system has no call for: a
// window mode apart from the fullscreen setting (a windowed launcher, Alt+Enter
// in it) and the mouse pointer (mouse_cursor). SDL's own calls on the window
// the SDK made; the SDK goes on applying ui.fullscreen as it changes. UI
// thread only.

namespace band3::window_mode {

bool IsFullscreen();
// borderless, or exclusive as the SDK set the window up; the setting is left
// as it is
void SetFullscreen(bool fullscreen);

bool PointerShown();
void ShowPointer(bool show);

}  // namespace band3::window_mode
