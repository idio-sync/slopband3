// Checks band3's adapter from its v0.10-style input drivers to a v0.11 input
// driver (src/Input/v011/legacy_adapter.h), with drivers made here.

#include <doctest/doctest.h>

#include <chrono>
#include <map>
#include <memory>
#include <vector>

#include "src/Input/v011/legacy_adapter.h"

using namespace band3::input;
using rex::input::DeviceId;
using rex::input::DeviceInfo;

namespace {

// a v0.10 driver with the devices a test gives it
class FakeDriver : public rex::input::InputDriver {
 public:
  FakeDriver() : InputDriver(nullptr, 0) {}
  std::vector<DeviceInfo> devices;
  std::map<uint64_t, uint16_t> buttons;
  rex::xam::X_INPUT_VIBRATION last_vibration{};
  uint64_t last_vibrated = 0;

  rex::X_STATUS Setup() override { return X_STATUS_SUCCESS; }
  void EnumerateDevices(std::vector<DeviceInfo>& out) override {
    out.insert(out.end(), devices.begin(), devices.end());
  }
  rex::X_RESULT GetDeviceState(DeviceId id, rex::xam::X_INPUT_STATE* out) override {
    auto it = buttons.find(uint64_t(id));
    if (it == buttons.end()) return X_ERROR_DEVICE_NOT_CONNECTED;
    *out = {};
    out->gamepad.buttons = it->second;
    return X_ERROR_SUCCESS;
  }
  rex::X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t, rex::xam::X_INPUT_CAPABILITIES* out) override {
    if (!buttons.count(uint64_t(id))) return X_ERROR_DEVICE_NOT_CONNECTED;
    *out = {};
    out->sub_type = 0x06;  // guitar
    return X_ERROR_SUCCESS;
  }
  rex::X_RESULT SetDeviceVibration(DeviceId id, rex::xam::X_INPUT_VIBRATION* v) override {
    last_vibrated = uint64_t(id);
    last_vibration = *v;
    return X_ERROR_SUCCESS;
  }
  rex::X_RESULT GetDeviceKeystroke(DeviceId, uint32_t, rex::xam::X_INPUT_KEYSTROKE*) override {
    return X_ERROR_EMPTY;
  }
};

DeviceInfo Device(uint64_t id, const char* name) {
  DeviceInfo info;
  info.id = DeviceId(id);
  info.name = name;
  info.subtype = 0x06;
  return info;
}

}  // namespace

TEST_CASE("EmptyDriver") {
  LegacyAdapter adapter;
  adapter.Add(std::make_unique<FakeDriver>());
  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  CHECK(devices.empty());
  CHECK_FALSE(adapter.GetDeviceState(rex::hid::PadDeviceID{1}).has_value());
}

TEST_CASE("StableIdsAndRouting") {
  LegacyAdapter adapter;
  auto first = std::make_unique<FakeDriver>();
  auto second = std::make_unique<FakeDriver>();
  FakeDriver* a = first.get();
  FakeDriver* b = second.get();
  a->devices = {Device(5, "guitar")};
  a->buttons[5] = 0x1000;
  b->devices = {Device(5, "drums")};  // the same id in another driver
  b->buttons[5] = 0x2000;
  adapter.Add(std::move(first));
  adapter.Add(std::move(second));

  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  REQUIRE(devices.size() == 2);
  CHECK(devices[0].id != devices[1].id);
  CHECK(devices[0].name == "guitar");
  std::vector<rex::hid::PadDevice> again;
  adapter.EnumerateDevices(again);
  REQUIRE(again.size() == 2);
  CHECK(again[0].id == devices[0].id);
  CHECK(again[1].id == devices[1].id);

  auto guitar = adapter.GetDeviceState(devices[0].id);
  auto drums = adapter.GetDeviceState(devices[1].id);
  REQUIRE(guitar.has_value());
  REQUIRE(drums.has_value());
  CHECK(guitar->buttons == 0x1000);
  CHECK(drums->buttons == 0x2000);
  auto caps = adapter.GetDeviceCapabilities(devices[1].id);
  REQUIRE(caps.has_value());
  CHECK(caps->subtype == 0x06);
  REQUIRE(adapter.SetDeviceVibration(devices[1].id, rex::hid::PadVibration{0x10, 0x20}).has_value());
  CHECK(b->last_vibrated == 5);
  CHECK(uint16_t(b->last_vibration.right_motor_speed) == 0x20);
}

// band3's drivers tag their ids in the top 32 bits ("B3VI" for the virtual instrument)
TEST_CASE("TaggedIdsRoute") {
  LegacyAdapter adapter;
  auto driver = std::make_unique<FakeDriver>();
  FakeDriver* d = driver.get();
  const uint64_t id = 0x4233564900000000ull + (uint64_t(1) << 24) + 3;
  d->devices = {Device(id, "virtual guitar")};
  d->buttons[id] = 0x0010;  // start
  adapter.Add(std::move(driver));
  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  REQUIRE(devices.size() == 1);
  auto state = adapter.GetDeviceState(devices[0].id);
  REQUIRE(state.has_value());
  CHECK(state->buttons == 0x0010);
}

TEST_CASE("RevisionChangesWithDevices") {
  LegacyAdapter adapter;
  auto driver = std::make_unique<FakeDriver>();
  FakeDriver* d = driver.get();
  adapter.Add(std::move(driver));
  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  const auto before = adapter.GetDeviceRevision();
  d->devices = {Device(9, "keys")};
  devices.clear();
  adapter.EnumerateDevices(devices);
  CHECK(adapter.GetDeviceRevision() != before);
  const auto after = adapter.GetDeviceRevision();
  devices.clear();
  adapter.EnumerateDevices(devices);
  CHECK(adapter.GetDeviceRevision() == after);
}

// v0.11 only enumerates a driver whose revision changed, so a device that
// appears later (a dongle the scanner finds, a MIDI port, a replug) has to
// change the revision by itself
TEST_CASE("RevisionSeesDevicesWithoutEnumerate") {
  LegacyAdapter adapter;
  adapter.set_scan_interval(std::chrono::milliseconds(0));
  auto driver = std::make_unique<FakeDriver>();
  FakeDriver* d = driver.get();
  adapter.Add(std::move(driver));
  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  const auto before = adapter.GetDeviceRevision();
  d->devices = {Device(9, "keys")};
  const auto plugged = adapter.GetDeviceRevision();
  CHECK(plugged != before);
  CHECK(adapter.GetDeviceRevision() == plugged);
  d->devices.clear();
  CHECK(adapter.GetDeviceRevision() != plugged);
}

// the PadInfo v0.11 reports for a player names band3's device behind it
TEST_CASE("PadInfoFindsDevice") {
  LegacyAdapter adapter;
  auto first = std::make_unique<FakeDriver>();
  auto second = std::make_unique<FakeDriver>();
  first->devices = {Device(5, "guitar")};
  second->devices = {Device(7, "drums")};
  adapter.Add(std::move(first));
  adapter.Add(std::move(second));
  std::vector<rex::hid::PadDevice> devices;
  adapter.EnumerateDevices(devices);
  REQUIRE(devices.size() == 2);
  CHECK(devices[0].info.vendor == LegacyAdapter::kPadVendor);
  CHECK(devices[0].info.product != devices[1].info.product);

  auto drums = adapter.FindByPadInfo(devices[1].info);
  REQUIRE(drums.has_value());
  CHECK(drums->driver == 1);
  CHECK(uint64_t(drums->info.id) == 7);
  CHECK(drums->info.name == "drums");

  rex::hid::PadInfo sdl;
  sdl.vendor = 0x045E;
  sdl.product = devices[1].info.product;
  CHECK_FALSE(adapter.FindByPadInfo(sdl).has_value());
}
