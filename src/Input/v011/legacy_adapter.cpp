#include "legacy_adapter.h"

#include "pad_convert.h"

#include <rex/logging/logger.h>

namespace band3::input {

namespace {

rex::Error NotConnected() {
  return rex::Error(rex::ErrorCategory::kNotFound, "the band3 device isn't connected");
}

}  // namespace

rex::u64 LegacyAdapter::IdFor(size_t driver, rex::u64 legacy) {
  const auto key = std::make_pair(driver, legacy);
  if (auto it = ids_.find(key); it != ids_.end()) return it->second;
  // the driver's own id when it's free, else one made from it and the driver's place
  rex::u64 id = legacy ? legacy : 1;
  for (rex::u64 n = 1; owners_.count(id); n++) {
    id = (legacy ^ (rex::u64(driver + 1) << 56)) + n;
  }
  ids_.emplace(key, id);
  owners_.emplace(id, key);
  return id;
}

bool LegacyAdapter::Owner(rex::hid::PadDeviceID id, size_t& driver,
                          rex::input::DeviceId& legacy) const {
  const auto it = owners_.find(id.value);
  if (it == owners_.end() || it->second.first >= drivers_.size()) return false;
  driver = it->second.first;
  legacy = rex::input::DeviceId(it->second.second);
  return true;
}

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
      device.id.value = IdFor(d, rex::u64(info.id));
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
  if (!Owner(id, d, legacy)) return std::unexpected(NotConnected());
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
  if (!Owner(id, d, legacy)) return std::unexpected(NotConnected());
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
  if (!Owner(id, d, legacy)) return std::unexpected(NotConnected());
  rex::xam::X_INPUT_VIBRATION x = ToXVibration(vibration);
  if (drivers_[d]->SetDeviceVibration(legacy, &x) != X_ERROR_SUCCESS) {
    return std::unexpected(NotConnected());
  }
  return rex::Ok();
}

}  // namespace band3::input
