// band3's folder settings (title.game_root, app.user_root, app.cache_root) as
// the SDK takes them.

#pragma once

#include <filesystem>
#include <string>

#include <rex/logging/logger.h>
#include <rex/settings_registry.h>
#include <rex/string/text.h>

#include "src/paths.h"
#include "src/sdk_compat/cvar.h"

namespace band3::sdk {

// A folder saved relative (band3.toml, the launcher) is relative to `anchor`,
// band3_config.ini's folder or band3's own without one (paths.h); the SDK would
// take it from the folder band3 was started in. One that names another setting
// ({app.root}/user) is the SDK's to work out, and stays as written.
inline void ResolveFolder(const char* setting, rex::SettingLayer layer,
                          const std::filesystem::path& anchor) {
  const std::string value = rex::cvar::GetFlagResolved(setting);
  if (value.empty() || rex::string::to_path(value).is_absolute()) return;
  const std::string resolved = rex::string::PathToUTF8(paths::Resolve(value, anchor));
  if (auto set = rex::GetSettingsRegistry().SetText(layer, setting, resolved); !set) {
    REXLOG_WARN("Folders: {} stays {} ({})", setting, value, set.error().GetDescription());
  }
}

}  // namespace band3::sdk
