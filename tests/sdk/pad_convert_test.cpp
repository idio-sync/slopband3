// Checks the conversions between v0.10's XInput structs (band3's drivers) and
// v0.11's pad types (src/Input/v011/pad_convert.h).

#include <doctest/doctest.h>

#include "src/Input/v011/pad_convert.h"

using namespace band3::input;

TEST_CASE("PadStateRoundTrip") {
  rex::xam::X_INPUT_STATE x{};
  x.packet_number = 7;
  x.gamepad.buttons = 0x9010;  // Y | back | start: the high bit too
  x.gamepad.left_trigger = 200;
  x.gamepad.right_trigger = 1;
  x.gamepad.thumb_lx = -32768;
  x.gamepad.thumb_ly = 32767;
  x.gamepad.thumb_rx = -1;
  x.gamepad.thumb_ry = 1234;
  const rex::hid::PadState pad = ToPadState(x);
  CHECK(pad.buttons == 0x9010);
  CHECK(pad.left_trigger == 200);
  CHECK(pad.right_trigger == 1);
  CHECK(pad.thumb_lx == -32768);
  CHECK(pad.thumb_ly == 32767);
  CHECK(pad.thumb_rx == -1);
  CHECK(pad.thumb_ry == 1234);
  const rex::xam::X_INPUT_STATE back = ToXState(pad, 9);
  CHECK(uint32_t(back.packet_number) == 9u);
  CHECK(uint16_t(back.gamepad.buttons) == 0x9010);
  CHECK(int16_t(back.gamepad.thumb_lx) == -32768);
  CHECK(int16_t(back.gamepad.thumb_rx) == -1);
}

TEST_CASE("PadCapsFromX") {
  rex::xam::X_INPUT_CAPABILITIES x{};
  x.type = 1;
  x.sub_type = 0x08;  // drum kit
  x.flags = 0x0002;   // wireless
  x.gamepad.buttons = 0xF3FF;
  x.gamepad.thumb_lx = -1;
  x.vibration.left_motor_speed = 0xFFFF;
  const rex::hid::PadCapabilities caps = ToPadCaps(x);
  CHECK(caps.subtype == 0x08);
  CHECK(caps.flags == 0x0002);
  CHECK(caps.supported.buttons == 0xF3FF);
  CHECK(caps.supported.thumb_lx == -1);
  CHECK(caps.motors.left_motor == 0xFFFF);
  CHECK(caps.motors.right_motor == 0);
}

// what v0.11 reports for a player, back as the XInput caps band3's hooks read
TEST_CASE("XCapsFromPad") {
  rex::hid::PadCapabilities caps;
  caps.subtype = 0x08;
  caps.flags = 0x0002;
  caps.supported.buttons = 0xF3FF;
  caps.supported.thumb_ly = -32768;
  caps.supported.right_trigger = 0xFF;
  caps.motors.right_motor = 0xFFFF;
  const rex::xam::X_INPUT_CAPABILITIES x = ToXCaps(caps);
  CHECK(x.type == 1);  // XINPUT_DEVTYPE_GAMEPAD
  CHECK(x.sub_type == 0x08);
  CHECK(uint16_t(x.flags) == 0x0002);
  CHECK(uint16_t(x.gamepad.buttons) == 0xF3FF);
  CHECK(int16_t(x.gamepad.thumb_ly) == -32768);
  CHECK(x.gamepad.right_trigger == 0xFF);
  CHECK(uint16_t(x.vibration.right_motor_speed) == 0xFFFF);
  CHECK(uint16_t(x.vibration.left_motor_speed) == 0);
}

TEST_CASE("VibrationToX") {
  const rex::xam::X_INPUT_VIBRATION x = ToXVibration(rex::hid::PadVibration{0x1234, 0xFEDC});
  CHECK(uint16_t(x.left_motor_speed) == 0x1234);
  CHECK(uint16_t(x.right_motor_speed) == 0xFEDC);
}
