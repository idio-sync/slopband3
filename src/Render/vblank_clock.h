#pragma once
// When the display refreshes, from the kernel (Linux's DRM), for
// native_phase_lock on band3's SDL_gpu present: SDL_gpu tells nothing of when
// a picture is shown, and that present paints as soon as there's a frame, so
// the paint's own time says nothing of the display's.
//
// Elsewhere than on Linux, and where it can't be told (no access to
// /dev/dri/card*, or two displays it can't tell apart), there's no clock and
// the lock doesn't steer.

#include <cstdint>
#include <optional>

#include "src/Render/vblank_model.h"

namespace band3::render::vblank {

// Looks again at which display to follow, `window`'s; logged as it changes.
// It can wait for the compositor, so not on a thread that draws: the frame
// cap's display poll, every couple of seconds (Hooks/graphics.cpp).
void Follow(const WindowDisplay& window);

// the rate of the display followed, 0 for none; any thread
double Hz();

// When the picture of the first refresh a frame published at `now_ns` (steady
// clock) can make is settled (vblank_model.h); nothing without a display to
// follow, or when the kernel has stopped telling (turned off, another mode:
// none is followed then until the next Follow). Any thread, some microseconds.
std::optional<int64_t> NextTaken(int64_t now_ns);

}  // namespace band3::render::vblank
