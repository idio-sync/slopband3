#include "legacy_adapter.h"

#include "pad_convert.h"

namespace band3::input {

namespace {

constexpr int kDriverShift = 48;
constexpr rex::u64 kLegacyMask = (rex::u64{1} << kDriverShift) - 1;

// the driver (from 0) and its own id behind a v0.11 id; false for an id that isn't ours
bool Split(rex::hid::PadDeviceID id, size_t count, size_t& driver, rex::input::DeviceId& legacy) {
  const rex::u64 place = id.value >> kDriverShift;
  if (place == 0 || place > count) return false;
  driver = static_cast<size_t>(place - 1);
  legacy = rex::input::DeviceId(id.value & kLegacyMask);
  return true;
}

rex::Error NotConnected() {
  return rex::Error(rex::ErrorCategory::kNotFound, "the band3 device isn't connected");
}

}  // namespace

void LegacyAdapter::Add(std::unique_ptr<rex::input::InputDriver> driver) {
  std::lock_guard lock(mutex_);
  drivers_.push_back(std::move(driver));
}

rex::Result<void> LegacyAdapter::Initialize(rex::IDriverContext&) {
  return rex::Ok();
}

void LegacyAdapter::Shutdown() {
  std::lock_guard lock(mutex_);
  drivers_.clear();
}

rex::u64 LegacyAdapter::GetDeviceRevision() const {
  std::lock_guard lock(mutex_);
  return revision_;
}

void LegacyAdapter::EnumerateDevices(std::vector<rex::hid::PadDevice>& out) {
  std::lock_guard lock(mutex_);
  std::vector<rex::u64> ids;
  for (size_t d = 0; d < drivers_.size(); d++) {
    std::vector<rex::input::DeviceInfo> found;
    drivers_[d]->EnumerateDevices(found);
    for (const rex::input::DeviceInfo& info : found) {
      rex::hid::PadDevice device;
      device.id.value = (rex::u64(d + 1) << kDriverShift) | (rex::u64(info.id) & kLegacyMask);
      device.name = info.name;
      ids.push_back(device.id.value);
      out.push_back(std::move(device));
    }
  }
  if (ids != last_ids_) {
    last_ids_ = std::move(ids);
    revision_++;
  }
}

rex::Result<rex::hid::PadState> LegacyAdapter::GetDeviceState(rex::hid::PadDeviceID id) {
  std::lock_guard lock(mutex_);
  size_t d = 0;
  rex::input::DeviceId legacy{};
  if (!Split(id, drivers_.size(), d, legacy)) return std::unexpected(NotConnected());
  rex::xam::X_INPUT_STATE state{};
  if (drivers_[d]->GetDeviceState(legacy, &state) != X_ERROR_SUCCESS) {
    return std::unexpected(NotConnected());
  }
  return ToPadState(state);
}

rex::Result<rex::hid::PadCapabilities> LegacyAdapter::GetDeviceCapabilities(rex::hid::PadDeviceID id) {
  std::lock_guard lock(mutex_);
  size_t d = 0;
  rex::input::DeviceId legacy{};
  if (!Split(id, drivers_.size(), d, legacy)) return std::unexpected(NotConnected());
  rex::xam::X_INPUT_CAPABILITIES caps{};
  if (drivers_[d]->GetDeviceCapabilities(legacy, 0, &caps) != X_ERROR_SUCCESS) {
    return std::unexpected(NotConnected());
  }
  return ToPadCaps(caps);
}

rex::Result<void> LegacyAdapter::SetDeviceVibration(rex::hid::PadDeviceID id,
                                                    const rex::hid::PadVibration& vibration) {
  std::lock_guard lock(mutex_);
  size_t d = 0;
  rex::input::DeviceId legacy{};
  if (!Split(id, drivers_.size(), d, legacy)) return std::unexpected(NotConnected());
  rex::xam::X_INPUT_VIBRATION x = ToXVibration(vibration);
  if (drivers_[d]->SetDeviceVibration(legacy, &x) != X_ERROR_SUCCESS) {
    return std::unexpected(NotConnected());
  }
  return rex::Ok();
}

}  // namespace band3::input
