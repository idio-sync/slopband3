#include "legacy_adapter.h"

#include "pad_convert.h"

namespace band3::input {

namespace {

rex::Error NotConnected() {
  return rex::Error(rex::ErrorCategory::kNotFound, "the band3 device isn't connected");
}

}  // namespace

rex::u64 LegacyAdapter::IdFor(size_t driver, rex::u64 legacy) const {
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

rex::u16 LegacyAdapter::ProductFor(rex::u64 id) const {
  if (auto it = products_.find(id); it != products_.end()) return it->second;
  // the next number no device has; after 65535 devices they come round again,
  // taking the numbers of devices long gone
  rex::u16 product = next_product_;
  while (product == 0 || (product_ids_.count(product) && connected_.count(product_ids_[product]))) {
    product++;
  }
  next_product_ = rex::u16(product + 1);
  if (auto old = product_ids_.find(product); old != product_ids_.end()) products_.erase(old->second);
  products_[id] = product;
  product_ids_[product] = id;
  return product;
}

bool LegacyAdapter::Owner(rex::hid::PadDeviceID id, size_t& driver,
                          rex::input::DeviceId& legacy) const {
  const auto it = owners_.find(id.value);
  if (it == owners_.end() || it->second.first >= drivers_.size()) return false;
  driver = it->second.first;
  legacy = rex::input::DeviceId(it->second.second);
  return true;
}

void LegacyAdapter::ScanLocked(std::vector<rex::hid::PadDevice>* out) const {
  std::vector<rex::u64> ids;
  std::map<rex::u64, Found> connected;
  for (size_t d = 0; d < drivers_.size(); d++) {
    std::vector<rex::input::DeviceInfo> found;
    drivers_[d]->EnumerateDevices(found);
    for (rex::input::DeviceInfo& info : found) {
      const rex::u64 id = IdFor(d, rex::u64(info.id));
      ids.push_back(id);
      if (out) {
        rex::hid::PadDevice device;
        device.id.value = id;
        device.name = info.name;
        device.info.type = rex::hid::PadType::kX360;
        device.info.vendor = kPadVendor;
        device.info.product = ProductFor(id);
        out->push_back(std::move(device));
      } else {
        ProductFor(id);
      }
      connected.insert_or_assign(id, Found{d, std::move(info)});
    }
  }
  connected_ = std::move(connected);
  last_scan_ = Clock::now();
  if (ids != last_ids_) {
    last_ids_ = std::move(ids);
    revision_++;
  }
}

void LegacyAdapter::Add(std::unique_ptr<rex::input::InputDriver> driver) {
  std::lock_guard lock(mutex_);
  drivers_.push_back(std::move(driver));
}

void LegacyAdapter::set_scan_interval(std::chrono::milliseconds interval) {
  std::lock_guard lock(mutex_);
  scan_interval_ = interval;
}

std::optional<LegacyAdapter::Found> LegacyAdapter::FindByPadInfo(const rex::hid::PadInfo& info) const {
  if (info.vendor != kPadVendor) return std::nullopt;
  std::lock_guard lock(mutex_);
  const auto id = product_ids_.find(info.product);
  if (id == product_ids_.end()) return std::nullopt;
  const auto found = connected_.find(id->second);
  if (found == connected_.end()) return std::nullopt;
  return found->second;
}

rex::Result<void> LegacyAdapter::Initialize(rex::IDriverContext&) {
  return rex::Ok();
}

void LegacyAdapter::Shutdown() {
  std::lock_guard lock(mutex_);
  drivers_.clear();
  connected_.clear();
}

rex::u64 LegacyAdapter::GetDeviceRevision() const {
  std::lock_guard lock(mutex_);
  if (!last_scan_ || Clock::now() - *last_scan_ >= scan_interval_) ScanLocked(nullptr);
  return revision_;
}

void LegacyAdapter::EnumerateDevices(std::vector<rex::hid::PadDevice>& out) {
  std::lock_guard lock(mutex_);
  ScanLocked(&out);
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
