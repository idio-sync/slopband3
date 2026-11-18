// band3's input on rexglue v0.11: a module compiled into band3.exe (handed to
// the app in OnRegisterModules) that registers band3's input driver, "band3",
// which the hid.drivers setting lists ahead of the SDK's sdl3.
#pragma once

#include <rex/module.h>

namespace band3::input {

// the module for App::OnRegisterModules; lives as long as the program
rex::IModule& Band3InputModule();

// the hid.drivers value band3 starts with: its own driver, then the SDK's
inline constexpr const char* kHidDrivers = "band3,sdl3";

}  // namespace band3::input
