#pragma once
// A device the input system has and the player it feeds (PlayerDevices), apart
// from input_system.h so code without the SDK (the unit tests) can use it.

#include <cstdint>
#include <string>

#include "device_kind.h"

namespace band3::input {

struct InputDevice {
    uint64_t id = 0;
    std::string name;
    std::string guid;
    DeviceKind kind = DeviceKind::kPad;
    // 1-4, or 0 when it feeds no player
    int player = 0;
    // the player left it out of the band (left_out_controllers)
    bool left_out = false;
    // a Steam Deck's own controls, left out while another controller is
    // connected (leave_out_deck_controls)
    bool deck_aside = false;
    // a Steam Input pad left out as the copy of a controller band3 reads
    // itself (steam_input.h)
    bool steam_copy = false;
};

}  // namespace band3::input
