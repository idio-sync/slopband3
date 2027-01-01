// band3's settings compatibility layer: rexglue v0.10's cvar API (rex/cvar.h),
// which v0.11 replaced with rex::Setting and the settings registry, kept for
// band3's code over the new one.
//
// Each band3 cvar is a rex::Setting<T> of one owner, scope "band3" (so
// "band3.renderer" in v0.11's terms), registered by RegisterSettings in the
// app's OnConfigure, which also maps every old flat name to it, so the config
// file, the environment and the command line take the old names as before.
// What v0.11's settings don't carry (category, the v0.10 lifecycle, range and
// allowed values, validators) lives in band3's side table (GetRegistry), which
// SetFlagByName enforces and band3's settings screens read; in the SDK every
// band3 setting is live.
//
// By-name calls also reach the SDK's own settings: an exact full name, or the
// one SDK setting whose name ends in "." + name ("vsync" is "gpu.vsync").

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/result.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

namespace band3::sdk_compat {

// the owner of every band3 setting, scope "band3"
rex::SettingOwner& Owner();

// Registers band3's settings with the registry and maps each old flat name to
// its "band3." name. Call once, in the app's OnConfigure, before the config
// file, the environment and the command line apply; a second call does nothing.
[[nodiscard]] rex::Result<void> RegisterSettings(rex::SettingsRegistry& registry);

}  // namespace band3::sdk_compat

namespace rex::cvar {

enum class FlagType { Boolean, Int32, Int64, Uint32, Uint64, Double, String, Command };

// when a setting may change (band3's own meaning; the SDK sees every band3 setting as live)
enum class Lifecycle {
  kInitOnly,        // only before FinalizeInit
  kHotReload,       // any time, at once
  kRequiresRestart  // any time, applies at the next start
};

// where a setting's value came from, lowest first
enum class Source { kDefault, kConfig, kEnvironment, kCommandLine, kRuntime };

struct Constraints {
  std::optional<double> min;
  std::optional<double> max;
  std::vector<std::string> allowed_values;
  std::function<bool(std::string_view)> custom_validator;

  bool HasRangeConstraint() const { return min.has_value() || max.has_value(); }
  bool HasAllowedValues() const { return !allowed_values.empty(); }
};

struct FlagEntry {
  std::string name;
  FlagType type;
  std::string category;
  std::string description;
  std::function<bool(std::string_view)> setter;
  std::function<std::string()> getter;
  std::function<void(std::string_view args)> command_callback;
  Lifecycle lifecycle = Lifecycle::kHotReload;
  Constraints constraints;
  std::string default_value;
  bool is_debug_only = false;
  Source source = Source::kDefault;
  // band3: the setting behind the entry (null for an SDK setting's synthesized entry)
  std::function<rex::SettingBase&()> setting;
};

// band3's own entries, sources brought up to date
std::vector<FlagEntry>& GetRegistry();

// The SDK's own settings, as v0.10's registry listed them beside band3's (the
// settings page's Every SDK setting, the settings reference): every registered
// setting no band3 entry is, sorted by name. Each is named as band3.toml keeps
// it: its v0.10 name where band3 reads that one (audio_mute), else its full
// name (gpu.vsync), which the SDK's loader reads quoted as band3 writes it. Its
// category is its owner's scope, but a key setting's is v0.10's for binds:
// Input/Keybinds/Controller for the pad's keys (hid.keybind_*), lists of
// chords, Input/Keybinds/System for any other.
std::vector<FlagEntry> SdkRegistry();

// the full name of the setting a name reaches (band3's, an old name, the SDK's
// by a unique last part), empty for none
std::string FullName(std::string_view name);

// forgets a band3 entry (its setting stays in the SDK registry)
void UnregisterFlag(std::string_view name);

bool SetFlagByName(std::string_view name, std::string_view value);
// a value a higher source already set is kept, and that counts as success
bool SetFlagFromCommandLine(std::string_view name, std::string_view value);
std::string GetFlagByName(std::string_view name);
// A path setting's value may name other settings, as the user data folder's
// default does ({app.root}/user), and GetFlagByName gives it as written. This
// gives the path it stands for; every other value as GetFlagByName does.
std::string GetFlagResolved(std::string_view name);
Source GetFlagSource(std::string_view name);

template <typename T>
T Query(std::string_view name);

std::vector<std::string> ListFlags();
std::vector<std::string> ListFlagsByCategory(std::string_view category);
// band3's entry, or one made for an SDK setting; null when neither has the name
const FlagEntry* GetFlagInfo(std::string_view name);
std::vector<std::string> GetPendingRestartFlags();
void ClearPendingRestartFlags();
void ResetToDefault(std::string_view name);
bool HasNonDefaultValue(std::string_view name);

using ChangeCallback = std::function<void(std::string_view name, std::string_view new_value)>;
void RegisterChangeCallback(std::string_view name, ChangeCallback callback);
void UnregisterChangeCallbacks(std::string_view name);

// Puts every band3 setting whose value its range, allowed values or validator
// refuses back to its default, with a warning. The config file, the
// environment and the command line set values through v0.11's registry, which
// doesn't know band3's constraints; the app calls this once they've applied.
void EnforceConstraints();

// startup is over: kInitOnly settings are fixed and kRequiresRestart changes are pending
void FinalizeInit();
bool IsFinalized();

inline bool ParseDouble(std::string_view s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  std::string str(s);
  out = std::strtod(str.c_str(), &end);
  return end != str.c_str() && *end == '\0';
}

// Records a band3 entry; the chain methods amend it. The entry is forgotten
// when the registrar goes (static destruction).
struct FlagRegistrar {
  std::string owned_name_;  // empty when the name was taken already

  explicit FlagRegistrar(FlagEntry entry);
  FlagRegistrar(FlagRegistrar&& other) noexcept : owned_name_(std::move(other.owned_name_)) {
    other.owned_name_.clear();
  }
  ~FlagRegistrar();

  FlagRegistrar&& range(double min_val, double max_val) &&;
  FlagRegistrar&& allowed(std::initializer_list<std::string> values) &&;
  FlagRegistrar&& lifecycle(Lifecycle lc) &&;
  FlagRegistrar&& debug_only() &&;
  FlagRegistrar&& validator(std::function<bool(std::string_view)> fn) &&;

  FlagRegistrar(const FlagRegistrar&) = delete;
  FlagRegistrar& operator=(const FlagRegistrar&) = delete;
  FlagRegistrar& operator=(FlagRegistrar&&) = delete;

 private:
  void apply_(const std::function<void(FlagEntry&)>& fn);
};

namespace detail {

template <typename T>
constexpr FlagType TypeOf() {
  if constexpr (std::is_same_v<T, bool>) return FlagType::Boolean;
  else if constexpr (std::is_same_v<T, std::int32_t>) return FlagType::Int32;
  else if constexpr (std::is_same_v<T, std::int64_t>) return FlagType::Int64;
  else if constexpr (std::is_same_v<T, std::uint32_t>) return FlagType::Uint32;
  else if constexpr (std::is_same_v<T, std::uint64_t>) return FlagType::Uint64;
  else if constexpr (std::is_same_v<T, double>) return FlagType::Double;
  else return FlagType::String;
}

// the entry for a REXCVAR_DEFINE_*'s setting
template <typename T>
FlagEntry MakeEntry(const char* name, const char* category, const char* description,
                    rex::Setting<T>& (*setting)()) {
  FlagEntry e;
  e.name = name;
  e.type = TypeOf<T>();
  e.category = category;
  e.description = description;
  e.default_value = setting().GetDefaultText();
  e.getter = [setting] { return setting().GetText(); };
  e.setter = [name = std::string(name)](std::string_view v) { return SetFlagByName(name, v); };
  e.setting = [setting]() -> rex::SettingBase& { return setting(); };
  return e;
}

}  // namespace detail

template <typename T>
T Query(std::string_view name) {
  const std::string text = GetFlagByName(name);
  if constexpr (std::is_same_v<T, std::string>) {
    return text;
  } else {
    T out{};
    if (!rex::detail::ParseSetting(text, out)) return T{};
    return out;
  }
}

namespace testing {
// every band3 setting back to its default, callbacks and pending restarts
// forgotten, FinalizeInit undone and the owner unregistered
void ResetAllForTesting();
}  // namespace testing

}  // namespace rex::cvar

// A band3 setting's value, by value (v0.10 returned a reference to its storage).
#define REXCVAR_DECLARE(type, name)    \
  ::rex::Setting<type>& FLAGS_##name##_setting_(); \
  type FLAGS_##name##_storage_()

#define REXCVAR_GET(name) (FLAGS_##name##_storage_())

#define REXCVAR_SET(name, value) \
  ((void)::rex::cvar::SetFlagByName(#name, ::rex::detail::RenderSetting(value)))

#define REXCVAR_QUERY(type, name) (::rex::cvar::Query<type>(#name))

#define REXCVAR_DETAIL_DEFINE(type, name, default_val, category, desc)                        \
  ::rex::Setting<type>& FLAGS_##name##_setting_() {                                           \
    static ::rex::Setting<type> setting(&::band3::sdk_compat::Owner(), #name,                  \
                                        static_cast<type>(default_val), desc);                 \
    return setting;                                                                            \
  }                                                                                            \
  type FLAGS_##name##_storage_() { return FLAGS_##name##_setting_().Get(); }                   \
  static auto _cvar_reg_##name = ::rex::cvar::FlagRegistrar(                                   \
      ::rex::cvar::detail::MakeEntry<type>(#name, category, desc, &FLAGS_##name##_setting_))

#define REXCVAR_DEFINE_BOOL(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(bool, name, default_val, category, desc)
#define REXCVAR_DEFINE_INT32(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(std::int32_t, name, default_val, category, desc)
#define REXCVAR_DEFINE_INT64(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(std::int64_t, name, default_val, category, desc)
#define REXCVAR_DEFINE_UINT32(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(std::uint32_t, name, default_val, category, desc)
#define REXCVAR_DEFINE_UINT64(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(std::uint64_t, name, default_val, category, desc)
#define REXCVAR_DEFINE_DOUBLE(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(double, name, default_val, category, desc)
#define REXCVAR_DEFINE_STRING(name, default_val, category, desc) \
  REXCVAR_DETAIL_DEFINE(std::string, name, default_val, category, desc)
