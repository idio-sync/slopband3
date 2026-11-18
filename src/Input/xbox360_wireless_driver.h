#pragma once
#include <memory>
#include <vector>
#include <rex/input/input_driver.h>
#include "steam_pads.h"

// Xbox 360 wireless adapters read by band3 itself on Linux, so each
// controller on one reports its own type (xbox360_wireless.h): a guitar as a
// guitar, a drum kit as a drum kit, a 360 controller as a gamepad. band3 takes
// the adapter's channels from xpad while it runs, and gives them back as it
// ends, or a watcher process does if band3 can't (a crash, a kill). Turned on
// by xbox360_wireless_adapter; nothing on other systems.

namespace band3::input {

// null where there's nothing to read them with (not Linux)
std::unique_ptr<rex::input::InputDriver> CreateXbox360WirelessDriver();

// the controllers it has, as the Steam pad matcher takes them (steam_pads.h):
// controllers SDL can't see, so a Steam pad copying one is left out
std::vector<PadSample> Xbox360WirelessSamples();

// whether the device (InputDevice::id) is a controller on an adapter band3 reads
bool IsXbox360Wireless(uint64_t id);

// Turns that controller off, as holding its guide button does; it then
// disconnects as any controller does. False when it isn't one band3 reads.
bool PowerOffXbox360Wireless(uint64_t id);

}
