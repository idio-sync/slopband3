// rexglue 0.11 port stub: what the rest of band3 calls in Input/input_system.cpp,
// mouse_menus_driver.cpp and keyboard_search_driver.cpp, which BAND3_PORT_STUBS
// leaves out (see README.md). Milestone B moved the player reads to
// src/Input/v011/game_input.cpp; what's left here is the launcher's and the
// dialogs' (player settings, remaps, the mouse in menus, keyboard search), which
// come back with Milestone D. Each answers "none".

#include <cstdint>
#include <optional>
#include <vector>

#include "src/Input/input_system.h"
#include "src/Input/keyboard_search_driver.h"
#include "src/Input/mouse_menus_driver.h"

namespace band3::input {

bool GameInputBlocked() { return false; }

bool RemapPlayers(const PlayerRoute&) { return false; }

void AddGameInputBlocker(rex::input::InputSystem&) {}
void RemoveGameInputBlocker(rex::input::InputSystem&) {}
void ApplyInputSettings() {}
bool InputBackendChanged() { return false; }
void FollowPlayerSettings() {}
std::optional<Caps360> ReadInputCaps(uint64_t) { return std::nullopt; }
std::optional<Gamepad360> ReadInputState(uint64_t) { return std::nullopt; }

}  // namespace band3::input
