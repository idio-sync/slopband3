// band3's v0.10-style input drivers (rex::input::InputDriver, from
// src/sdk_compat/v010) as one v0.11 input driver. A device's v0.11 id is its
// driver's own id (band3's drivers tag theirs, "B3VI" and so on, so they don't
// meet), or a made-up one when two drivers use the same id; a device keeps its
// id for as long as the adapter lives.
#pragma once

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/hid/input_driver.h>
#include <rex/input/input_driver.h>

namespace band3::input {

class LegacyAdapter : public rex::hid::IInputDriver {
 public:
  // The vendor in the PadInfo of each of band3's devices, whose product is the
  // device's number here: v0.11 says which pad a player holds only through its
  // PadInfo, so that's how band3 finds its own device behind a player
  // (FindByPadInfo). No USB vendor has it.
  static constexpr rex::u16 kPadVendor = 0xB3B3;

  // one of band3's devices: the driver (its place in Add's order) and what the
  // driver said about it at the last look
  struct Found {
    size_t driver = 0;
    rex::input::DeviceInfo info;
  };

  // takes a v0.10 driver, already set up; the order is their priority
  void Add(std::unique_ptr<rex::input::InputDriver> driver);

  // How often GetDeviceRevision asks the drivers for their devices (v0.11 asks
  // a driver for its devices only after its revision changes). 250 ms unless
  // set; 0 looks every time, for tests.
  void set_scan_interval(std::chrono::milliseconds interval);

  // band3's device behind the PadInfo v0.11 reports for a player, while it's connected
  std::optional<Found> FindByPadInfo(const rex::hid::PadInfo& info) const;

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
  using Clock = std::chrono::steady_clock;

  // the v0.11 id of (driver, its own id), made the first time it's seen
  rex::u64 IdFor(size_t driver, rex::u64 legacy) const;
  // the PadInfo product of a v0.11 id, made the first time it's seen
  rex::u16 ProductFor(rex::u64 id) const;
  // the driver and its own id behind a v0.11 id; false for one the adapter never gave
  bool Owner(rex::hid::PadDeviceID id, size_t& driver, rex::input::DeviceId& legacy) const;
  // asks every driver for its devices, adds them to `out` if given, and moves the
  // revision on when the list changed; mutex_ held
  void ScanLocked(std::vector<rex::hid::PadDevice>* out) const;

  std::vector<std::unique_ptr<rex::input::InputDriver>> drivers_;
  mutable std::mutex mutex_;
  std::chrono::milliseconds scan_interval_{250};
  // what the last scan found, which GetDeviceRevision (const for v0.11) renews
  mutable std::map<std::pair<size_t, rex::u64>, rex::u64> ids_;
  mutable std::map<rex::u64, std::pair<size_t, rex::u64>> owners_;
  mutable std::map<rex::u64, rex::u16> products_;
  mutable std::map<rex::u16, rex::u64> product_ids_;
  mutable rex::u16 next_product_ = 1;
  mutable std::map<rex::u64, Found> connected_;
  mutable std::vector<rex::u64> last_ids_;
  mutable rex::u64 revision_ = 0;
  mutable std::optional<Clock::time_point> last_scan_;
};

}  // namespace band3::input
