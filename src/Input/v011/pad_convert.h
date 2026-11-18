// Between v0.10's XInput structs (big-endian, rex::xam, what band3's drivers
// fill) and v0.11's host-order pad types (rex::hid, what its input system reads).
#pragma once

#include <cstdint>

#include <rex/hid/pad.h>
#include <rex/xam/input.h>

namespace band3::input {

rex::hid::PadState ToPadState(const rex::xam::X_INPUT_STATE& x);
rex::xam::X_INPUT_STATE ToXState(const rex::hid::PadState& pad, uint32_t packet);
rex::hid::PadCapabilities ToPadCaps(const rex::xam::X_INPUT_CAPABILITIES& x);
rex::xam::X_INPUT_VIBRATION ToXVibration(const rex::hid::PadVibration& v);

}  // namespace band3::input
