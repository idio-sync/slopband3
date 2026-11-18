#pragma once
// The harness's picture of the game on rexglue v0.11 when nothing better is
// there (the emulated GPU's picture: v0.11 keeps its presenter to itself): the
// window's client area as drawn, captured as `band3ctl window shot` does
// (PrintWindow with PW_RENDERFULLCONTENT). It includes band3's and the SDK's
// overlays and is the window's size. The window must not be minimized
// (`window offscreen` restores it out of sight), and over a disconnected
// remote session it comes back black. Windows only; any thread.

#include <cstdint>
#include <string>
#include <vector>

namespace band3::test {

// RGBA (R in the low byte) and its size, or an error
std::string CaptureGameWindow(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height);

}  // namespace band3::test
