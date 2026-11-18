// rexglue 0.11 port stub, removed by milestone B (band3's input as v0.11 hid
// drivers): what the rest of band3 calls in Input/input_system.cpp,
// mouse_menus_driver.cpp and keyboard_search_driver.cpp, which BAND3_PORT_STUBS
// leaves out (see README.md). There's no band3 input system: every answer is
// "none" and the SDK's own hid drivers read the pads.

#include <cstdint>
#include <optional>
#include <vector>

#include "src/Input/input_system.h"
#include "src/Input/keyboard_search_driver.h"
#include "src/Input/mouse_menus_driver.h"

namespace band3::input {

rex::input::InputSystem* GameInputSystem() { return nullptr; }

bool GameInputBlocked() { return false; }

bool RemapPlayers(const PlayerRoute&) { return false; }

uint8_t GameGuitarSubtype(uint32_t, uint8_t reported) { return reported; }

std::vector<InputDevice> PlayerDevices() { return {}; }

std::optional<Caps360> GameDrumCaps(uint32_t, const Caps360&) { return std::nullopt; }

void SetKeyboardSearchMode(keyboard_search::Mode) {}

std::optional<keyboard_search::Key> TakeKeyboardSearchKey() { return std::nullopt; }

void AddMouseMenuPresses(uint32_t, rex::input::X_INPUT_STATE*) {}

std::optional<HoverPointer> TakeHoverPointer(uint64_t) { return std::nullopt; }

void HoverApplied(uint64_t, bool) {}

uint32_t MouseMenuPlayer() { return 0; }

HoverPointer LastHoverPointer() { return {}; }

void TypeAsFocused(bool) {}

void AddGameInputBlocker(rex::input::InputSystem&) {}
void RemoveGameInputBlocker(rex::input::InputSystem&) {}
void ApplyInputSettings() {}
bool InputBackendChanged() { return false; }
void FollowPlayerSettings() {}
std::optional<Caps360> ReadInputCaps(uint64_t) { return std::nullopt; }
std::optional<Gamepad360> ReadInputState(uint64_t) { return std::nullopt; }

}  // namespace band3::input
