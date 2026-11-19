#include "resolution_scale.h"

#include <string>

#include <rex/logging/logger.h>

namespace band3::render {

void ApplyResolutionScale(rex::SettingsRegistry& settings, int32_t scale) {
  const std::string text = std::to_string(scale);
  for (const std::string_view name : kDrawScaleSettings) {
    // a value a higher layer holds is kept, not an error
    if (auto set = settings.SetText(rex::SettingLayer::kTitle, name, text); !set) {
      REXLOG_WARN("Render scale: {} refuses {}: {}", name, text, set.error().GetDescription());
    }
  }
}

}  // namespace band3::render
