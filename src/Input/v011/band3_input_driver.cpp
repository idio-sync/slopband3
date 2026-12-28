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

class Module final : public rex::Module, public rex::IDriverModule {
 public:
  REX_MODULE_NAME("band3-input")
  REX_SERVES(rex::IDriverModule)

  rex::Result<void> Connect(rex::IInterfaceFactory& factory) override {
    g_factory = &factory;
    return rex::Ok();
  }
  void Disconnect() override { g_factory = nullptr; }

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
