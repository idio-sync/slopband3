#include "bind_table.h"

#include <algorithm>

namespace band3::binds {

void BindTable::Set(std::string_view setting, rex::VirtualKey key, std::function<void()> action) {
  Remove(setting);
  binds_.push_back(Bind{std::string(setting), key, std::move(action)});
}

void BindTable::SetKey(std::string_view setting, rex::VirtualKey key) {
  for (Bind& bind : binds_) {
    if (bind.setting == setting) bind.key = key;
  }
}

void BindTable::Remove(std::string_view setting) {
  std::erase_if(binds_, [&](const Bind& bind) { return bind.setting == setting; });
}

bool BindTable::OnKeyDown(rex::VirtualKey key, bool repeat) {
  if (repeat || key == rex::VirtualKey::kNone) return false;
  // by name, each looked up again as it runs: an action may remove binds
  std::vector<std::string> on_key;
  for (const Bind& bind : binds_) {
    if (bind.key == key) on_key.push_back(bind.setting);
  }
  bool ran = false;
  for (const std::string& setting : on_key) {
    const auto it = std::find_if(binds_.begin(), binds_.end(),
                                 [&](const Bind& bind) { return bind.setting == setting && bind.key == key; });
    if (it == binds_.end()) continue;
    const std::function<void()> action = it->action;
    action();
    ran = true;
  }
  return ran;
}

bool BindTable::Press(std::string_view setting) {
  const auto it =
      std::find_if(binds_.begin(), binds_.end(), [&](const Bind& bind) { return bind.setting == setting; });
  if (it == binds_.end()) return false;
  const std::function<void()> action = it->action;
  action();
  return true;
}

bool BindTable::HasKey(rex::VirtualKey key) const {
  if (key == rex::VirtualKey::kNone) return false;
  return std::any_of(binds_.begin(), binds_.end(), [&](const Bind& bind) { return bind.key == key; });
}

void BindTable::FollowKeyName(std::string_view setting, std::string_view name,
                              const std::function<rex::VirtualKey(std::string_view)>& parse) {
  for (Bind& bind : binds_) {
    if (bind.setting != setting || (bind.followed && bind.key_name == name)) continue;
    bind.key = parse(name);
    bind.key_name = std::string(name);
    bind.followed = true;
  }
}

std::vector<std::string> BindTable::Settings() const {
  std::vector<std::string> settings;
  for (const Bind& bind : binds_) settings.push_back(bind.setting);
  return settings;
}

}  // namespace band3::binds
