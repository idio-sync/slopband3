// band3's key binds in the app (rexglue 0.11 port, Milestone D): the bind_*
// settings (each holds a key's name, "Escape", "F6"), the actions band3's app
// gives them, and the UI system's key events that run them (bind_table.h).
// v0.10's SDK made these settings with RegisterBind; v0.11 has no such binds,
// so band3 defines them. UI thread, except Press (any thread: it runs the
// action on the UI thread).
#pragma once

#include <functional>
#include <string_view>

namespace rex::ui {
class IUISystem;
}

namespace band3::binds {

// Starts taking the UI system's key events; Stop before the UI system goes.
void Start(rex::ui::IUISystem& ui);
void Stop();

// The bind whose setting is `setting` runs `action` when its key goes down.
void Register(std::string_view setting, std::function<void()> action);
void Unregister(std::string_view setting);

// Runs the bind as its key would (the harness's PressBind, the menu
// shortcut), in the dialogs' next draw, where ImGui's frame is current (as
// its key does); false for no such bind. Any thread.
bool Press(std::string_view setting);

// ImGui's frame as the dialogs last drew, for key code outside a frame
// (launcher::KeyCaptureActive takes it). Any thread.
int Frame();

// Runs `fn` in the dialogs' next draw, inside a frame's build: ImGui's context
// is current and no overlay render can overlap it (whichever GPU renders them),
// and a dialog may be closed there (not its own). False before Start or after
// Stop. Any thread.
bool RunInFrame(std::function<void()> fn);

}  // namespace band3::binds
