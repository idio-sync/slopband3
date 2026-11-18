#include "pad_convert.h"

namespace band3::input {

namespace {

rex::hid::PadState FromGamepad(const rex::xam::X_INPUT_GAMEPAD& g) {
  rex::hid::PadState pad;
  pad.buttons = g.buttons;
  pad.left_trigger = g.left_trigger;
  pad.right_trigger = g.right_trigger;
  pad.thumb_lx = g.thumb_lx;
  pad.thumb_ly = g.thumb_ly;
  pad.thumb_rx = g.thumb_rx;
  pad.thumb_ry = g.thumb_ry;
  return pad;
}

}  // namespace

rex::hid::PadState ToPadState(const rex::xam::X_INPUT_STATE& x) {
  return FromGamepad(x.gamepad);
}

rex::xam::X_INPUT_STATE ToXState(const rex::hid::PadState& pad, uint32_t packet) {
  rex::xam::X_INPUT_STATE x{};
  x.packet_number = packet;
  x.gamepad.buttons = pad.buttons;
  x.gamepad.left_trigger = pad.left_trigger;
  x.gamepad.right_trigger = pad.right_trigger;
  x.gamepad.thumb_lx = pad.thumb_lx;
  x.gamepad.thumb_ly = pad.thumb_ly;
  x.gamepad.thumb_rx = pad.thumb_rx;
  x.gamepad.thumb_ry = pad.thumb_ry;
  return x;
}

rex::hid::PadCapabilities ToPadCaps(const rex::xam::X_INPUT_CAPABILITIES& x) {
  rex::hid::PadCapabilities caps;
  caps.subtype = x.sub_type;
  caps.flags = x.flags;
  caps.supported = FromGamepad(x.gamepad);
  caps.motors.left_motor = x.vibration.left_motor_speed;
  caps.motors.right_motor = x.vibration.right_motor_speed;
  return caps;
}

rex::xam::X_INPUT_CAPABILITIES ToXCaps(const rex::hid::PadCapabilities& caps) {
  rex::xam::X_INPUT_CAPABILITIES x{};
  x.type = 1;
  x.sub_type = caps.subtype;
  x.flags = caps.flags;
  x.gamepad = ToXState(caps.supported, 0).gamepad;
  x.vibration.left_motor_speed = caps.motors.left_motor;
  x.vibration.right_motor_speed = caps.motors.right_motor;
  return x;
}

rex::xam::X_INPUT_VIBRATION ToXVibration(const rex::hid::PadVibration& v) {
  rex::xam::X_INPUT_VIBRATION x{};
  x.left_motor_speed = v.left_motor;
  x.right_motor_speed = v.right_motor;
  return x;
}

}  // namespace band3::input
