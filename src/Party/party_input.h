#pragma once
#include <array>
#include <cstdint>
#include "menu_lock.h"

namespace rex::input {
struct X_INPUT_STATE;
}

// The party queue's place between the controllers and the game (menu_lock.h
// has the rules). Any thread.

namespace band3::party_queue {

// party.cpp, as the host's settings change
void SetLockRules(const LockRules& rules);

// what was pressed on the controllers themselves since the last call, locked or not
struct PadPresses {
    bool any = false;
    bool back = false;
};
PadPresses TakePadPresses();
// the host's remote; false when that player has no controller (0: the first)
bool PressRemote(int player, uint16_t buttons);
std::array<bool, Remote::kPlayers> ConnectedPads();

// From the game's XInputGetState (src/Hooks/input_lock.cpp), after each read
// and before band3 adds presses of its own: what of the controller's state the
// game may see, and the host's presses. `state` null: no controller.
void OnPadRead(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base);
// The same hold on a state read elsewhere, for the pro instruments' bytes
// (src/Hooks/pro_instruments.cpp)
void FilterPad(uint32_t user, rex::input::X_INPUT_STATE& state);

}  // namespace band3::party_queue
