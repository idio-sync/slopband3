// band3's v0.10-style input drivers (rex::input::InputDriver, from
// src/sdk_compat/v010) as one v0.11 input driver. A device's v0.11 id is its
// driver's own id (band3's drivers tag theirs, "B3VI" and so on, so they don't
// meet), or a made-up one when two drivers use the same id; a device keeps its
// id for as long as the adapter lives.
#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/hid/input_driver.h>
#include <rex/input/input_driver.h>

namespace band3::input {

class LegacyAdapter : public rex::hid::IInputDriver {
 public:
  // takes a v0.10 driver, already set up; the order is their priority
  void Add(std::unique_ptr<rex::input::InputDriver> driver);

  // the drivers, for code that needs band3's own (the virtual instrument)
  const std::vector<std::unique_ptr<rex::input::InputDriver>>& drivers() const { return drivers_; }

  std::string_view GetName() const override { return "band3"; }
  rex::Result<void> Initialize(rex::IDriverContext& context) override;
  void Shutdown() override;
  rex::u64 GetDeviceRevision() const override;
  void EnumerateDevices(std::vector<rex::hid::PadDevice>& out) override;
  rex::Result<rex::hid::PadState> GetDeviceState(rex::hid::PadDeviceID id) override;
  rex::Result<rex::hid::PadCapabilities> GetDeviceCapabilities(rex::hid::PadDeviceID id) override;
  rex::Result<void> SetDeviceVibration(rex::hid::PadDeviceID id,
                                       const rex::hid::PadVibration& vibration) override;

 private:
  // the v0.11 id of (driver, its own id), made the first time it's seen
  rex::u64 IdFor(size_t driver, rex::u64 legacy);
  // the driver and its own id behind a v0.11 id; false for one the adapter never gave
  bool Owner(rex::hid::PadDeviceID id, size_t& driver, rex::input::DeviceId& legacy) const;

  std::vector<std::unique_ptr<rex::input::InputDriver>> drivers_;
  std::map<std::pair<size_t, rex::u64>, rex::u64> ids_;
  std::map<rex::u64, std::pair<size_t, rex::u64>> owners_;
  mutable std::mutex mutex_;
  std::vector<rex::u64> last_ids_;
  rex::u64 revision_ = 0;
  uint32_t packet_ = 0;
};

}  // namespace band3::input
