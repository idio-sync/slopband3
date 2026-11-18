// band3's input on rexglue v0.11: a module compiled into band3.exe (handed to
// the app in OnRegisterModules) that registers band3's input driver, "band3",
// which the hid.drivers setting lists ahead of the SDK's sdl3.
#pragma once

#include <optional>

#include <rex/module.h>

#include "src/Input/v011/legacy_adapter.h"

namespace band3::input {

// the module for App::OnRegisterModules; lives as long as the program
rex::IModule& Band3InputModule();

// band3's device behind the PadInfo v0.11 reports for a player (GetPadInfo);
// nullopt for another driver's pad, or while band3's driver isn't running
std::optional<LegacyAdapter::Found> FindBand3Device(const rex::hid::PadInfo& info);

// the hid.drivers value band3 starts with: its own driver, then the SDK's
inline constexpr const char* kHidDrivers = "band3,sdl3";

}  // namespace band3::input
