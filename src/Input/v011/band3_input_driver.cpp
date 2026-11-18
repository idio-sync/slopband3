#include "band3_input_driver.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include <rex/driver.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/hid/input_driver.h>
#include <rex/logging/logger.h>

namespace band3::input {

namespace {

// band3's input driver. (Milestone B, task 1: registered and selected, no devices yet.)
class Band3InputDriver final : public rex::hid::IInputDriver {
 public:
  std::string_view GetName() const override { return "band3"; }

  rex::Result<void> Initialize(rex::IDriverContext&) override {
    REXLOG_INFO("input: band3's driver is up");
    return rex::Ok();
  }

  void Shutdown() override {}

  rex::u64 GetDeviceRevision() const override { return 0; }

  void EnumerateDevices(std::vector<rex::hid::PadDevice>& out) override {
    (void)out;
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("input: band3's driver lists its devices (none yet)");
    }
  }

  rex::Result<rex::hid::PadState> GetDeviceState(rex::hid::PadDeviceID) override {
    return rex::Err<rex::hid::PadState>(rex::ErrorCategory::kNotFound, "no such band3 device");
  }

  rex::Result<rex::hid::PadCapabilities> GetDeviceCapabilities(rex::hid::PadDeviceID) override {
    return rex::Err<rex::hid::PadCapabilities>(rex::ErrorCategory::kNotFound,
                                               "no such band3 device");
  }

  rex::Result<void> SetDeviceVibration(rex::hid::PadDeviceID, const rex::hid::PadVibration&) override {
    return rex::Ok();
  }

 private:
  bool logged_ = false;
};

std::unique_ptr<rex::IDriver> CreateBand3InputDriver() {
  return std::make_unique<Band3InputDriver>();
}

constexpr rex::DriverRegistration kDrivers[] = {
    {rex::DriverType::kInput, "band3", rex::GraphicsFamily::kNone, &CreateBand3InputDriver},
};

class Module final : public rex::IModule, public rex::IDriverModule {
 public:
  REX_MODULE_SERVES(rex::IDriverModule)

  std::string_view GetName() const override { return "band3-input"; }
  rex::Result<void> Connect(rex::IInterfaceFactory&) override { return rex::Ok(); }
  void Disconnect() override {}
  rex::Result<void> Init() override { return rex::Ok(); }
  void Shutdown() override {}
  rex::IInterface* QueryInterface(std::string_view name, rex::u32 version) override {
    return rex::FindModuleInterface<rex::IDriverModule>(*this, name, version);
  }

  std::span<const rex::DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace

rex::IModule& Band3InputModule() {
  static Module module;
  return module;
}

}  // namespace band3::input
