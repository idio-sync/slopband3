// band3's GPU on rexglue v0.11 (rexglue 0.11 port, Milestone C): a graphics
// driver, "band3", that the SDK's graphics system runs when gpu.driver names
// it (--gpu.driver=band3). It serves the guest's GPU (ring buffer, registers)
// and presents to the window on the SDK's present thread: WaitForFrame,
// BeginPresent, the overlays (RenderOverlays), EndPresent. Task 2 is a stub
// that logs the calls and presents nothing; band3's native GPU moves in from
// Task 3 (docs/port/rexglue-0.11.md, Milestone C).
#pragma once

#include <rex/module.h>

namespace band3::render {

// the module for App::OnRegisterModules; lives as long as the program
rex::IModule& Band3GpuModule();

// the driver's name in gpu.driver
inline constexpr const char* kGpuDriverName = "band3";

}  // namespace band3::render
