#pragma once
#include <memory>
#include <mutex>
#include <vector>
#include <rex/input/input_driver.h>

// A place for one of band3's own drivers (HID instruments, MIDI drums, MIDI
// keyboard, MIDI guitar), which the launcher starts and stops as their
// settings change (driver_follow.h). The input driver they're in can't take a
// driver out, so the slot stays and the driver inside it comes and goes. Those
// drivers keep process-wide state, so the old one is gone before a new one
// starts. (v0.10's input_system.cpp had it; on rexglue 0.11 the seat driver's
// LegacyAdapter holds the slots.)

namespace band3::input {

class DriverSlot final : public rex::input::InputDriver {
public:
    DriverSlot() : InputDriver(nullptr, 0) {}

    rex::X_STATUS Setup() override { return X_STATUS_SUCCESS; }

    bool running() {
        std::lock_guard<std::mutex> lock(mutex_);
        return driver_ != nullptr;
    }

    // Stops the driver inside, then starts `create`'s, if it sets up; with no
    // `create`, leaves the slot empty. True if a driver runs in it now.
    bool Restart(std::unique_ptr<rex::input::InputDriver> (*create)()) {
        std::lock_guard<std::mutex> lock(mutex_);
        driver_.reset();
        if (!create) return false;
        auto driver = create();
        if (!driver || driver->Setup() != X_STATUS_SUCCESS) return false;
        driver_ = std::move(driver);
        return true;
    }

    void EnumerateDevices(std::vector<rex::input::DeviceInfo>& out) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (driver_) driver_->EnumerateDevices(out);
    }

    rex::X_RESULT GetDeviceState(rex::input::DeviceId id, rex::input::X_INPUT_STATE* out_state) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return driver_ ? driver_->GetDeviceState(id, out_state) : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    rex::X_RESULT GetDeviceCapabilities(rex::input::DeviceId id, uint32_t flags,
                                        rex::input::X_INPUT_CAPABILITIES* out_caps) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return driver_ ? driver_->GetDeviceCapabilities(id, flags, out_caps)
                       : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    rex::X_RESULT SetDeviceVibration(rex::input::DeviceId id,
                                     rex::input::X_INPUT_VIBRATION* vibration) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return driver_ ? driver_->SetDeviceVibration(id, vibration) : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    rex::X_RESULT GetDeviceKeystroke(rex::input::DeviceId id, uint32_t flags,
                                     rex::input::X_INPUT_KEYSTROKE* out_keystroke) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return driver_ ? driver_->GetDeviceKeystroke(id, flags, out_keystroke)
                       : X_ERROR_DEVICE_NOT_CONNECTED;
    }

private:
    std::mutex mutex_;
    std::unique_ptr<rex::input::InputDriver> driver_;
};

}
