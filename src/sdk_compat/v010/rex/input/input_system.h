// Port stub (rexglue 0.11 port, removed by Milestone B): rexglue v0.10's input
// system, which band3's InputSystem extended. Every pad reads as not connected;
// in Milestone A the SDK's own hid system serves the game.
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
  X_RESULT GetCapabilities(uint32_t, uint32_t, X_INPUT_CAPABILITIES*) {
    return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  }
  X_RESULT GetState(uint32_t, X_INPUT_STATE*) { return kernel::X_ERROR_DEVICE_NOT_CONNECTED; }
  X_RESULT GetStateForUI(uint32_t, X_INPUT_STATE*) {
    return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  }
  X_RESULT SetState(uint32_t, X_INPUT_VIBRATION*) { return kernel::X_ERROR_DEVICE_NOT_CONNECTED; }
  X_RESULT GetKeystroke(uint32_t, uint32_t, X_INPUT_KEYSTROKE*) {
    return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  }
  void AddUIInputBlocker() {}
  void RemoveUIInputBlocker() {}
  void RefreshDevices() {}
  template <typename Policy>
  void SetFocusPolicy(Policy) {}
};

}  // namespace rex::input
