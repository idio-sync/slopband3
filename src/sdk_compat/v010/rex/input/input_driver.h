// Port stub (rexglue 0.11 port, removed by Milestone B): rexglue v0.10's input
// driver base, for band3's instrument and keyboard drivers. Compiles only; in
// Milestone A no driver is attached (the SDK's own hid drivers read the pads).
// See src/sdk_compat/v010/README.md.
#pragma once

#include <cstddef>
#include <functional>
#include <vector>

#include <rex/input/device.h>
#include <rex/input/input.h>

namespace rex::ui {
class Window;
}

namespace rex::input {

class InputSystem;

class InputDriver {
 public:
  virtual ~InputDriver() = default;

  virtual X_STATUS Setup() = 0;
  virtual void EnumerateDevices(std::vector<DeviceInfo>& out) = 0;
  virtual X_RESULT GetDeviceState(DeviceId id, X_INPUT_STATE* out_state) = 0;
  virtual X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t flags,
                                         X_INPUT_CAPABILITIES* out_caps) = 0;
  virtual X_RESULT SetDeviceVibration(DeviceId id, X_INPUT_VIBRATION* vibration) = 0;
  virtual X_RESULT GetDeviceKeystroke(DeviceId id, uint32_t flags,
                                      X_INPUT_KEYSTROKE* out_keystroke) = 0;
  virtual void OnWindowAvailable(rex::ui::Window* /*window*/) {}

  void set_is_active_callback(std::function<bool()> is_active_callback) {
    is_active_callback_ = std::move(is_active_callback);
  }

 protected:
  explicit InputDriver(rex::ui::Window* window, size_t window_z_order)
      : window_(window), window_z_order_(window_z_order) {}
  rex::ui::Window* window() const { return window_; }
  size_t window_z_order() const { return window_z_order_; }
  bool is_active() const { return !is_active_callback_ || is_active_callback_(); }

 private:
  rex::ui::Window* window_;
  size_t window_z_order_;
  std::function<bool()> is_active_callback_ = nullptr;
};

}  // namespace rex::input
