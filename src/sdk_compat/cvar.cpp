// band3's settings compatibility layer, see cvar.h.

#include "src/sdk_compat/cvar.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include <rex/logging/logger.h>
#include <rex/string/text.h>

namespace band3::sdk_compat {

namespace {
constexpr std::string_view kScope = "band3";
bool g_registered = false;
}  // namespace

rex::SettingOwner& Owner() {
  static rex::SettingOwner owner{kScope};
  return owner;
}

}  // namespace band3::sdk_compat

namespace rex::cvar {

namespace {

std::recursive_mutex& Mutex() {
  static std::recursive_mutex m;
  return m;
}

std::vector<FlagEntry>& Entries() {
  static std::vector<FlagEntry> entries;
  return entries;
}

FlagEntry* FindEntry(std::string_view name) {
  for (FlagEntry& e : Entries()) {
    if (e.name == name) return &e;
  }
  return nullptr;
}

bool g_finalized = false;

std::set<std::string>& Pending() {
  static std::set<std::string> pending;
  return pending;
}

// Never destroyed: at exit its guards would run against SDK settings already
// gone (a static of the SDK's DLLs), which crashed band3's exit
std::map<std::string, std::vector<ScopeGuard>, std::less<>>& Watches() {
  static auto* watches = new std::map<std::string, std::vector<ScopeGuard>, std::less<>>;
  return *watches;
}

// an SDK name's full name, found once
std::map<std::string, std::string, std::less<>>& SdkNames() {
  static std::map<std::string, std::string, std::less<>> names;
  return names;
}

// FindSdk's names searched for and not found, when, and the ambiguous ones it
// has warned about; callers come from any thread, some without Mutex() held
std::mutex& SdkCacheMutex() {
  static std::mutex mutex;
  return mutex;
}
std::map<std::string, std::chrono::steady_clock::time_point, std::less<>>& SdkMisses() {
  static std::map<std::string, std::chrono::steady_clock::time_point, std::less<>> misses;
  return misses;
}
std::set<std::string, std::less<>>& SdkWarned() {
  static std::set<std::string, std::less<>> warned;
  return warned;
}

// entries made for SDK settings (GetFlagInfo), kept so the pointers stay good
std::map<std::string, std::unique_ptr<FlagEntry>, std::less<>>& SdkEntries() {
  static std::map<std::string, std::unique_ptr<FlagEntry>, std::less<>> entries;
  return entries;
}

Source SourceOf(SettingLayer layer) {
  switch (layer) {
    case SettingLayer::kDefault:
    // band3's own startup defaults (OnConfigure) are defaults to everything after
    case SettingLayer::kTitle:
      return Source::kDefault;
    case SettingLayer::kFile:
      return Source::kConfig;
    case SettingLayer::kEnvironment:
      return Source::kEnvironment;
    case SettingLayer::kCommandLine:
      return Source::kCommandLine;
    case SettingLayer::kRuntime:
    case SettingLayer::kLock:
      return Source::kRuntime;
  }
  return Source::kDefault;
}

// v0.10 SDK names v0.11 renamed past what the suffix search finds. The registry
// resolves its own old names on writes but has no lookup for reads, so band3
// keeps the ones it reads by name (seen in v0.11's "X is now Y" notices).
constexpr std::pair<std::string_view, std::string_view> kSdkRenames[] = {
    {"audio_mute", "apu.mute"},
    {"audio_maxqframes", "apu.max_queued_frames"},
    {"fullscreen", "ui.fullscreen"},
    {"window_width", "ui.window_width"},
    {"window_height", "ui.window_height"},
    // the folders, as band3's launcher and settings name them
    {"game_data_root", "title.game_root"},
    {"user_data_root", "app.user_root"},
    {"cache_root", "app.cache_root"},
};

// An SDK setting by name: its full name, a v0.10 name v0.11 renamed, or the one
// whose name ends in "." + name.
SettingBase* FindSdk(std::string_view name) {
  auto& registry = GetSettingsRegistry();
  // (first: the registry finds some by their old names too, with a line in the
  // log every time)
  for (const auto& [old_name, new_name] : kSdkRenames) {
    if (old_name == name) {
      if (auto found = registry.Find(new_name)) return *found;
    }
  }
  if (auto found = registry.Find(name)) return *found;
  // a miss is looked for again a while later (an SDK owner may register after
  // startup), so a frame's lookups don't each walk the registry
  constexpr auto kMissRetry = std::chrono::seconds(1);
  std::lock_guard cache_lock(SdkCacheMutex());
  auto& misses = SdkMisses();
  auto& names = SdkNames();
  if (auto it = names.find(name); it != names.end()) {
    if (auto found = registry.Find(it->second)) return *found;
  }
  const auto now = std::chrono::steady_clock::now();
  if (auto it = misses.find(name); it != misses.end() && now - it->second < kMissRetry) return nullptr;
  const std::string suffix = "." + std::string(name);
  SettingBase* match = nullptr;
  int matches = 0;
  for (SettingBase* s : registry.Enumerate()) {
    if (s->GetName().ends_with(suffix)) {
      match = s;
      ++matches;
    }
  }
  if (matches == 1) {
    misses.erase(std::string(name));
    names.emplace(std::string(name), match->GetName());
    return match;
  }
  misses.insert_or_assign(std::string(name), now);
  if (matches > 1 && SdkWarned().emplace(name).second) {
    REXLOG_WARN("settings: '{}' names {} SDK settings; give the full name", name, matches);
  }
  return nullptr;
}

// band3's setting for a name, else the SDK's
SettingBase* Resolve(std::string_view name) {
  if (FlagEntry* e = FindEntry(name)) return &e->setting();
  if (name.starts_with("band3.")) {
    if (FlagEntry* e = FindEntry(name.substr(6))) return &e->setting();
  }
  return FindSdk(name);
}

bool PassesConstraints(const FlagEntry& e, std::string_view value) {
  const Constraints& c = e.constraints;
  if (c.HasRangeConstraint()) {
    double v = 0;
    if (!ParseDouble(value, v)) return false;
    if (c.min && v < *c.min) return false;
    if (c.max && v > *c.max) return false;
  }
  if (c.HasAllowedValues() &&
      std::find(c.allowed_values.begin(), c.allowed_values.end(), value) == c.allowed_values.end()) {
    return false;
  }
  if (c.custom_validator && !c.custom_validator(value)) return false;
  return true;
}

bool SetAt(SettingLayer layer, std::string_view name, std::string_view value) {
  std::lock_guard lock(Mutex());
  if (FlagEntry* e = FindEntry(name.starts_with("band3.") ? name.substr(6) : name)) {
    if (!PassesConstraints(*e, value)) {
      REXLOG_WARN("settings: {} refuses '{}'", e->name, value);
      return false;
    }
    if (g_finalized && e->lifecycle == Lifecycle::kInitOnly) {
      REXLOG_WARN("settings: {} can't change after startup", e->name);
      return false;
    }
    SettingBase& s = e->setting();
    const std::string before = s.GetText();
    if (auto result = s.SetText(layer, value); !result) {
      // a value a higher layer holds stays, which v0.10 counted as success
      if (s.GetLayer() > layer && static_cast<bool>(s.Check(value))) return true;
      REXLOG_WARN("settings: {} = '{}': {}", e->name, value, result.error().GetDescription());
      return false;
    }
    if (g_finalized && e->lifecycle == Lifecycle::kRequiresRestart && s.GetText() != before) {
      Pending().insert(e->name);
    }
    return true;
  }
  auto& registry = GetSettingsRegistry();
  // A full name, or one of the SDK's own old names for a setting it has, goes
  // through the registry. Any other is looked up here first: the registry parks
  // a name it doesn't know for an owner yet to come, and drops the value of one
  // it retired (game_data_root since v0.13), and calls both success.
  const auto found = registry.Find(name);
  if (found) {
    if (auto result = registry.SetText(layer, name, value)) return true;
  } else if (SettingBase* s = FindSdk(name)) {
    if (auto result = s->SetText(layer, value)) return true;
    if (s->GetLayer() > layer && static_cast<bool>(s->Check(value))) return true;
  } else if (registry.IsAlias(name) && !found.error().message.ends_with(" was removed")) {
    // an old name whose setting isn't registered yet, such as a graphics driver's
    if (auto result = registry.SetText(layer, name, value)) return true;
  }
  REXLOG_WARN("settings: couldn't set {} to '{}'", name, value);
  return false;
}

// calls fn after every change of a setting, whatever its type
ScopeGuard Watch(SettingBase& s, std::function<void()> fn) {
  auto typed = [&]<typename T>() {
    return static_cast<Setting<T>&>(s).OnChange([fn](const T&) { fn(); });
  };
  switch (s.GetType()) {
    case SettingType::kBool:
      return typed.template operator()<bool>();
    case SettingType::kI32:
      return typed.template operator()<i32>();
    case SettingType::kI64:
      return typed.template operator()<i64>();
    case SettingType::kU32:
      return typed.template operator()<u32>();
    case SettingType::kU64:
      return typed.template operator()<u64>();
    case SettingType::kF64:
      return typed.template operator()<f64>();
    case SettingType::kString:
      return typed.template operator()<std::string>();
    case SettingType::kPath:
      return typed.template operator()<std::filesystem::path>();
  }
  return ScopeGuard();
}

FlagType FlagTypeOf(SettingType type) {
  switch (type) {
    case SettingType::kBool:
      return FlagType::Boolean;
    case SettingType::kI32:
      return FlagType::Int32;
    case SettingType::kI64:
      return FlagType::Int64;
    case SettingType::kU32:
      return FlagType::Uint32;
    case SettingType::kU64:
      return FlagType::Uint64;
    case SettingType::kF64:
      return FlagType::Double;
    case SettingType::kString:
    case SettingType::kPath:
      return FlagType::String;
  }
  return FlagType::String;
}

Lifecycle LifecycleOf(SettingMode mode) {
  switch (mode) {
    case SettingMode::kNormal:
      return Lifecycle::kHotReload;
    case SettingMode::kRequiresRestart:
      return Lifecycle::kRequiresRestart;
    case SettingMode::kInitOnly:
    case SettingMode::kLockedInGame:
      return Lifecycle::kInitOnly;
  }
  return Lifecycle::kHotReload;
}

}  // namespace

FlagRegistrar::FlagRegistrar(FlagEntry entry) {
  std::lock_guard lock(Mutex());
  if (FindEntry(entry.name)) {
    REXLOG_ERROR("settings: {} is defined twice", entry.name);
    return;
  }
  owned_name_ = entry.name;
  Entries().push_back(std::move(entry));
}

FlagRegistrar::~FlagRegistrar() {
  if (!owned_name_.empty()) UnregisterFlag(owned_name_);
}

void FlagRegistrar::apply_(const std::function<void(FlagEntry&)>& fn) {
  std::lock_guard lock(Mutex());
  if (owned_name_.empty()) return;
  if (FlagEntry* e = FindEntry(owned_name_)) fn(*e);
}

FlagRegistrar&& FlagRegistrar::range(double min_val, double max_val) && {
  apply_([=](FlagEntry& e) {
    e.constraints.min = min_val;
    e.constraints.max = max_val;
  });
  return std::move(*this);
}

FlagRegistrar&& FlagRegistrar::allowed(std::initializer_list<std::string> values) && {
  std::vector<std::string> vals(values);
  apply_([&](FlagEntry& e) { e.constraints.allowed_values = vals; });
  return std::move(*this);
}

FlagRegistrar&& FlagRegistrar::lifecycle(Lifecycle lc) && {
  apply_([=](FlagEntry& e) { e.lifecycle = lc; });
  return std::move(*this);
}

FlagRegistrar&& FlagRegistrar::debug_only() && {
  apply_([](FlagEntry& e) { e.is_debug_only = true; });
  return std::move(*this);
}

FlagRegistrar&& FlagRegistrar::validator(std::function<bool(std::string_view)> fn) && {
  apply_([&](FlagEntry& e) { e.constraints.custom_validator = fn; });
  return std::move(*this);
}

std::vector<FlagEntry>& GetRegistry() {
  std::lock_guard lock(Mutex());
  for (FlagEntry& e : Entries()) e.source = SourceOf(e.setting().GetLayer());
  return Entries();
}

std::vector<FlagEntry> SdkRegistry() {
  std::lock_guard lock(Mutex());
  std::vector<FlagEntry> out;
  for (SettingBase* s : GetSettingsRegistry().Enumerate()) {
    const std::string& full = s->GetName();
    const std::string_view scope = s->GetOwner().GetScope();
    if (scope == band3::sdk_compat::kScope) continue;
    // the name band3.toml keeps it under: band3's v0.10 name for it, else its own
    std::string name = full;
    for (const auto& [old_name, new_name] : kSdkRenames) {
      if (new_name == full) name = std::string(old_name);
    }
    const SettingConstraints& c = s->GetConstraints();
    FlagEntry e;
    e.name = name;
    e.type = FlagTypeOf(s->GetType());
    e.category = std::string(scope);
    if (c.key_chord) {
      const bool pad_key = scope == "hid" && full.starts_with("hid.keybind_");
      e.category = pad_key ? "Input/Keybinds/Controller" : "Input/Keybinds/System";
    }
    e.description = s->GetHelp();
    e.default_value = s->GetDefaultText();
    e.lifecycle = LifecycleOf(c.mode);
    e.constraints.min = c.min;
    e.constraints.max = c.max;
    e.constraints.allowed_values = c.allowed;
    e.is_debug_only = c.debug_only;
    e.source = SourceOf(s->GetLayer());
    e.getter = [full] { return GetFlagByName(full); };
    e.setter = [full](std::string_view v) { return SetFlagByName(full, v); };
    out.push_back(std::move(e));
  }
  std::ranges::sort(out, {}, &FlagEntry::name);
  return out;
}

std::string FullName(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (SettingBase* s = Resolve(name)) return s->GetName();
  return {};
}

void UnregisterFlag(std::string_view name) {
  std::lock_guard lock(Mutex());
  auto& entries = Entries();
  std::erase_if(entries, [&](const FlagEntry& e) { return e.name == name; });
}

bool SetFlagByName(std::string_view name, std::string_view value) {
  return SetAt(SettingLayer::kRuntime, name, value);
}

bool SetFlagFromCommandLine(std::string_view name, std::string_view value) {
  return SetAt(SettingLayer::kCommandLine, name, value);
}

std::string GetFlagByName(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (SettingBase* s = Resolve(name)) return s->GetText();
  return {};
}

std::string GetFlagResolved(std::string_view name) {
  std::lock_guard lock(Mutex());
  SettingBase* s = Resolve(name);
  if (!s) return {};
  std::string text = s->GetText();
  // as written unless it names a setting, so a path keeps the form it was given in
  if (s->GetType() != SettingType::kPath || text.find('{') == std::string::npos) return text;
  return rex::string::PathToUTF8(static_cast<Setting<std::filesystem::path>&>(*s).Get());
}

Source GetFlagSource(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (SettingBase* s = Resolve(name)) return SourceOf(s->GetLayer());
  return Source::kDefault;
}

std::vector<std::string> ListFlags() {
  std::lock_guard lock(Mutex());
  std::vector<std::string> names;
  for (const FlagEntry& e : Entries()) names.push_back(e.name);
  return names;
}

std::vector<std::string> ListFlagsByCategory(std::string_view category) {
  std::lock_guard lock(Mutex());
  std::vector<std::string> names;
  for (const FlagEntry& e : Entries()) {
    if (e.category == category) names.push_back(e.name);
  }
  return names;
}

const FlagEntry* GetFlagInfo(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (FlagEntry* e = FindEntry(name)) {
    e->source = SourceOf(e->setting().GetLayer());
    return e;
  }
  SettingBase* s = FindSdk(name);
  if (!s) return nullptr;
  auto& made = SdkEntries()[std::string(name)];
  if (!made) made = std::make_unique<FlagEntry>();
  FlagEntry& e = *made;
  const SettingConstraints& c = s->GetConstraints();
  e.name = std::string(name);
  e.type = FlagTypeOf(s->GetType());
  e.category = s->GetOwner().GetScope();
  e.description = s->GetHelp();
  e.default_value = s->GetDefaultText();
  e.lifecycle = LifecycleOf(c.mode);
  e.constraints.min = c.min;
  e.constraints.max = c.max;
  e.constraints.allowed_values = c.allowed;
  e.is_debug_only = c.debug_only;
  e.source = SourceOf(s->GetLayer());
  e.getter = [n = e.name] { return GetFlagByName(n); };
  e.setter = [n = e.name](std::string_view v) { return SetFlagByName(n, v); };
  return &e;
}

std::vector<std::string> GetPendingRestartFlags() {
  std::lock_guard lock(Mutex());
  return {Pending().begin(), Pending().end()};
}

void ClearPendingRestartFlags() {
  std::lock_guard lock(Mutex());
  Pending().clear();
}

void ResetToDefault(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (SettingBase* s = Resolve(name)) {
    if (auto result = s->Reset(); !result) {
      REXLOG_WARN("settings: couldn't reset {}: {}", name, result.error().GetDescription());
    }
  }
}

bool HasNonDefaultValue(std::string_view name) {
  std::lock_guard lock(Mutex());
  if (SettingBase* s = Resolve(name)) return s->GetText() != s->GetDefaultText();
  return false;
}

void RegisterChangeCallback(std::string_view name, ChangeCallback callback) {
  std::lock_guard lock(Mutex());
  SettingBase* s = Resolve(name);
  if (!s) {
    REXLOG_WARN("settings: no setting {} to watch", name);
    return;
  }
  Watches()[std::string(name)].push_back(
      Watch(*s, [s, n = std::string(name), callback = std::move(callback)] {
        callback(n, s->GetText());
      }));
}

void UnregisterChangeCallbacks(std::string_view name) {
  std::vector<ScopeGuard> guards;
  {
    std::lock_guard lock(Mutex());
    auto& watches = Watches();
    if (auto it = watches.find(name); it != watches.end()) {
      guards = std::move(it->second);
      watches.erase(it);
    }
  }
  // the guards run here, outside the lock
}

void EnforceConstraints() {
  std::lock_guard lock(Mutex());
  for (FlagEntry& e : Entries()) {
    SettingBase& s = e.setting();
    const std::string value = s.GetText();
    if (PassesConstraints(e, value)) continue;
    if (auto reset = s.Reset(); !reset) {
      REXLOG_WARN("settings: {} = '{}' is out of its range and can't go back to its default: {}",
                  e.name, value, reset.error().GetDescription());
      continue;
    }
    REXLOG_WARN("settings: {} = '{}' is out of its range; using the default, '{}'", e.name, value,
                s.GetText());
  }
}

void FinalizeInit() {
  std::lock_guard lock(Mutex());
  g_finalized = true;
}

bool IsFinalized() {
  std::lock_guard lock(Mutex());
  return g_finalized;
}

namespace testing {

void ResetAllForTesting() {
  std::map<std::string, std::vector<ScopeGuard>, std::less<>> watches;
  {
    std::lock_guard lock(Mutex());
    watches = std::move(Watches());
    Watches().clear();
    for (FlagEntry& e : Entries()) (void)e.setting().Reset();
    Pending().clear();
    {
      std::lock_guard cache_lock(SdkCacheMutex());
      SdkNames().clear();
      SdkMisses().clear();
      SdkWarned().clear();
    }
    g_finalized = false;
    if (band3::sdk_compat::g_registered) {
      GetSettingsRegistry().Unregister(band3::sdk_compat::Owner());
      band3::sdk_compat::g_registered = false;
    }
  }
}

}  // namespace testing

}  // namespace rex::cvar

namespace band3::sdk_compat {

rex::Result<void> RegisterSettings(rex::SettingsRegistry& registry) {
  std::lock_guard lock(rex::cvar::Mutex());
  if (g_registered) return rex::Ok();
  if (auto result = registry.Register(Owner()); !result) return result;
  g_registered = true;
  for (const rex::cvar::FlagEntry& e : rex::cvar::Entries()) {
    registry.AddAlias(e.name, std::string(kScope) + "." + e.name);
  }
  // the names a band3.toml from the v0.10 builds has for SDK settings; v0.16
  // retired the folders', and would ignore the player's
  for (const auto& [old_name, new_name] : rex::cvar::kSdkRenames) registry.AddAlias(old_name, new_name);
  return rex::Ok();
}

}  // namespace band3::sdk_compat
