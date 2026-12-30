#pragma once
#include <array>
#include <cstdint>
#include "menu_lock.h"

#include <rex/input/input.h>

// The party queue's place between the controllers and the game (menu_lock.h
// has the rules). Any thread.

namespace band3::party_queue {

// party.cpp, as the host's settings change
void SetLockRules(const LockRules& rules);

// the host's remote; false when that player has no controller (0: the first)
bool PressRemote(int player, uint16_t buttons);
std::array<bool, Remote::kPlayers> ConnectedPads();
// seconds since anything was pressed for each player, locked or not
std::array<double, Remote::kPlayers> IdlePads();
// for IdlePads: OnPadRead has the controller's own presses, and this is for
// those added since (the mouse's, the host's)
void NotePad(uint32_t user, const rex::input::X_INPUT_STATE* state);

// From the game's XInputGetState (src/Hooks/input_lock.cpp), after each read
// and before band3 adds presses of its own: what of the controller's state the
// game may see, and the host's presses. `state` null: no controller.
void OnPadRead(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base);
// The same hold on a state read elsewhere, for the pro instruments' bytes
// (src/Hooks/pro_instruments.cpp)
void FilterPad(uint32_t user, rex::input::X_INPUT_STATE& state);

}  // namespace band3::party_queue
