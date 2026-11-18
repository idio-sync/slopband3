// band3's dialogs taking the controllers from the game, on rexglue v0.11 (see
// input_system.h's AddGameInputBlocker). v0.10's input system blanked the
// game's reads itself; v0.11's UI block (IInputSystem::AcquireUIBlock) would
// blank band3's own reads too, so band3 blanks the game's in its hook of the
// game's XInputGetState (Hooks/input_lock.cpp, BlockGameRead) instead, and its
// dialogs read the pads through v0.11 as they are (GetStateForUI).

#include <atomic>

#include <rex/input/input_system.h>

#include "src/Input/input_system.h"

namespace band3::input {

namespace {
std::atomic<int> g_blockers{0};
}

void AddGameInputBlocker(rex::input::InputSystem&) { g_blockers.fetch_add(1); }

void RemoveGameInputBlocker(rex::input::InputSystem&) {
  // never below none: a dialog that lets go twice doesn't unblock another's hold
  int held = g_blockers.load();
  while (held > 0 && !g_blockers.compare_exchange_weak(held, held - 1)) {
  }
}

bool GameInputBlocked() { return g_blockers.load() > 0; }

void BlockGameRead(rex::xam::X_INPUT_STATE& state) {
  if (!GameInputBlocked()) return;
  // still connected, so the game doesn't see its players drop; the packet
  // number stays, as nothing changed
  state.gamepad = {};
}

}  // namespace band3::input
