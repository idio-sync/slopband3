// Port stand-in (rexglue 0.11 port): rexglue v0.10's input system, which band3's
// hooks and dialogs read a player through. Since Milestone B the player reads
// (GetCapabilities, GetState) and the UI block go to v0.11's rex::hid input
// system (src/Input/v011/game_input.cpp); the rest still answers "not
// connected" until the launcher and dialogs come back (Milestone D).
// See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include <rex/input/device.h>
#include <rex/input/input.h>
#include <rex/input/input_driver.h>

namespace rex::ui {
class Window;
}

namespace rex::input {

class InputSystem {
 public:
  explicit InputSystem(rex::ui::Window* = nullptr) {}
  virtual ~InputSystem() = default;

  void AddDriver(std::unique_ptr<InputDriver>) {}
  void AttachWindow(rex::ui::Window*) {}
  void SetActiveCallback(std::function<bool()>) {}
  // a player's pad (0-3), as v0.11 reports it
  X_RESULT GetCapabilities(uint32_t user, uint32_t flags, X_INPUT_CAPABILITIES* out);
  X_RESULT GetState(uint32_t user, X_INPUT_STATE* out);
  // band3's dialogs' read: the pad as it is, while the game's is blanked
  // (band3::input::BlockGameRead)
  X_RESULT GetStateForUI(uint32_t user, X_INPUT_STATE* out) { return GetState(user, out); }
  X_RESULT SetState(uint32_t, X_INPUT_VIBRATION*) { return kernel::X_ERROR_DEVICE_NOT_CONNECTED; }
  X_RESULT GetKeystroke(uint32_t, uint32_t, X_INPUT_KEYSTROKE*) {
    return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  }
  void AddUIInputBlocker();
  void RemoveUIInputBlocker();
  void RefreshDevices() {}
  template <typename Policy>
  void SetFocusPolicy(Policy) {}
};

}  // namespace rex::input
