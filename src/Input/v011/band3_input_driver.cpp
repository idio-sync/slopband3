#include "band3_input_driver.h"

#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

#include <rex/driver.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/hid/input_driver.h>
#include <rex/logging/logger.h>

#include "src/Input/hid_instruments.h"
#include "src/Input/midi_drums_driver.h"
#include "src/Input/midi_guitar_driver.h"
#include "src/Input/midi_keys_driver.h"
#include "src/Input/v011/legacy_adapter.h"
#include "src/Input/virtual_instrument.h"
#include "src/Input/xbox360_wireless_driver.h"
#include "src/sdk_compat/cvar.h"

REXCVAR_DECLARE(bool, xbox360_wireless_adapter);
REXCVAR_DECLARE(bool, hid_instruments);
REXCVAR_DECLARE(bool, midi_drums);
REXCVAR_DECLARE(bool, midi_keys);
REXCVAR_DECLARE(bool, midi_guitar);

namespace band3::input {

namespace {

// one of band3's v0.10-style drivers, kept when it sets up
void AddIfSetUp(LegacyAdapter& adapter, std::unique_ptr<rex::input::InputDriver> driver,
                const char* what) {
  if (!driver) return;
  if (driver->Setup() != X_STATUS_SUCCESS) {
    REXLOG_WARN("input: band3's {} didn't set up; it's left out", what);
    return;
  }
  REXLOG_INFO("input: band3's {} is on", what);
  adapter.Add(std::move(driver));
}

class Band3InputDriver;

// the running driver, for FindBand3Device
std::mutex g_running_mutex;
Band3InputDriver* g_running = nullptr;

// band3's input driver: its own drivers, in v0.10's order and under its settings
// (src/Input/input_system.cpp's Build). Settings changes apply at the next start
// until the settings screens come back (Milestone D); v0.11 assigns the players.
class Band3InputDriver final : public LegacyAdapter {
 public:
  ~Band3InputDriver() override { Forget(); }

  void Shutdown() override {
    Forget();
    LegacyAdapter::Shutdown();
  }

  rex::Result<void> Initialize(rex::IDriverContext& context) override {
    {
      std::lock_guard lock(g_running_mutex);
      g_running = this;
    }
    AddIfSetUp(*this, CreateVirtualInstrumentDriver(), "virtual instrument");
    if (REXCVAR_GET(xbox360_wireless_adapter)) {
      AddIfSetUp(*this, CreateXbox360WirelessDriver(), "Xbox 360 wireless adapter");
    }
    if (REXCVAR_GET(hid_instruments)) {
      AddIfSetUp(*this, CreateHidInstrumentDriver(), "HID instruments");
      // v0.10's input system skipped SDL's copies of them (IsSdlCopyOfHidInstrument);
      // v0.11 only merges pads with a serial, which these have none of
      HideHidInstrumentsFromSdl();
    }
    if (REXCVAR_GET(midi_drums)) AddIfSetUp(*this, CreateMidiDrumsDriver(), "MIDI drums");
    if (REXCVAR_GET(midi_keys)) AddIfSetUp(*this, CreateMidiKeysDriver(), "MIDI keys");
    if (REXCVAR_GET(midi_guitar)) AddIfSetUp(*this, CreateMidiGuitarDriver(), "MIDI guitar");
    return LegacyAdapter::Initialize(context);
  }

 private:
  void Forget() {
    std::lock_guard lock(g_running_mutex);
    if (g_running == this) g_running = nullptr;
  }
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

std::optional<LegacyAdapter::Found> FindBand3Device(const rex::hid::PadInfo& info) {
  std::lock_guard lock(g_running_mutex);
  return g_running ? g_running->FindByPadInfo(info) : std::nullopt;
}

}  // namespace band3::input
