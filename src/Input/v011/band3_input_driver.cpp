#include "band3_input_driver.h"

#include <memory>
#include <span>
#include <string_view>

#include <rex/driver.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>

#include "src/Input/v011/seat_driver.h"

namespace band3::input {

namespace {

// the factory the module connected with, for the seat driver's SDL driver
rex::IInterfaceFactory* g_factory = nullptr;

std::unique_ptr<rex::IDriver> CreateBand3InputDriver() { return std::make_unique<SeatDriver>(g_factory); }

constexpr rex::DriverRegistration kDrivers[] = {
    {rex::DriverType::kInput, "band3", rex::GraphicsFamily::kNone, &CreateBand3InputDriver},
};

class Module final : public rex::IModule, public rex::IDriverModule {
 public:
  REX_MODULE_SERVES(rex::IDriverModule)

  std::string_view GetName() const override { return "band3-input"; }
  rex::Result<void> Connect(rex::IInterfaceFactory& factory) override {
    g_factory = &factory;
    return rex::Ok();
  }
  void Disconnect() override { g_factory = nullptr; }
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

std::optional<LegacyAdapter::Found> FindBand3Device(const rex::hid::PadInfo& info) {
  std::optional<LegacyAdapter::Found> found;
  WithSeatDriver([&](SeatDriver& seats) { found = seats.FindBand3(info); });
  return found;
}

}  // namespace band3::input
