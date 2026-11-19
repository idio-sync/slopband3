#pragma once
#include <string_view>

#include <rex/settings_registry.h>

// The SDK's own overlays on rexglue v0.11: its settings menu (F4), debug
// overlay (F3), log console (the backtick, which opens Rock Band 3 Deluxe's
// console) and achievements list (F7). band3 has its own of each (the pause
// menu's settings, the FPS counter, the banners), as main has by unregistering
// v0.10's binds for them; on v0.11 each overlay's hotkey is its setting
// ui.bind.<name>, which band3 locks unbound, so nothing of the SDK's UI opens.

namespace band3::launcher {

inline constexpr std::string_view kSdkOverlayBinds[] = {"ui.bind.settings", "ui.bind.debug", "ui.bind.console",
                                                        "ui.bind.achievements"};

// locks each overlay's hotkey unbound (an empty chord); a name not registered
// yet takes it when its overlay is added
void TurnOffSdkOverlays(rex::SettingsRegistry& settings);

}  // namespace band3::launcher
