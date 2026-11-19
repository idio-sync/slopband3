#include "sdk_overlays.h"

#include <rex/logging/logger.h>

namespace band3::launcher {

void TurnOffSdkOverlays(rex::SettingsRegistry& settings) {
  for (const std::string_view bind : kSdkOverlayBinds) {
    if (auto locked = settings.SetText(rex::SettingLayer::kLock, bind, ""); !locked) {
      REXLOG_WARN("SDK overlays: couldn't unbind {}: {}", bind, locked.error().GetDescription());
    }
  }
}

}  // namespace band3::launcher
