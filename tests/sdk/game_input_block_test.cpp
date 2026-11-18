// Checks band3's dialogs taking the controllers from the game on v0.11
// (src/Input/v011/game_input_block.cpp): the blockers nest, and while any is
// held the game's read of a pad comes back neutral, still connected.

#include <doctest/doctest.h>

#include <rex/input/input_system.h>

#include "src/Input/input_system.h"

using namespace band3::input;

TEST_CASE("GameInputBlockersNest") {
  rex::input::InputSystem system;
  CHECK_FALSE(GameInputBlocked());
  AddGameInputBlocker(system);
  AddGameInputBlocker(system);
  CHECK(GameInputBlocked());
  RemoveGameInputBlocker(system);
  CHECK(GameInputBlocked());
  RemoveGameInputBlocker(system);
  CHECK_FALSE(GameInputBlocked());
}

TEST_CASE("BlockedReadIsNeutral") {
  rex::input::InputSystem system;
  rex::xam::X_INPUT_STATE state{};
  state.packet_number = 7;
  state.gamepad.buttons = 0x1000;
  state.gamepad.left_trigger = 200;
  state.gamepad.thumb_lx = -300;
  BlockGameRead(state);
  CHECK(uint16_t(state.gamepad.buttons) == 0x1000);  // nothing held: left alone
  AddGameInputBlocker(system);
  BlockGameRead(state);
  CHECK(uint16_t(state.gamepad.buttons) == 0);
  CHECK(state.gamepad.left_trigger == 0);
  CHECK(int16_t(state.gamepad.thumb_lx) == 0);
  CHECK(uint32_t(state.packet_number) == 7);
  RemoveGameInputBlocker(system);
}
