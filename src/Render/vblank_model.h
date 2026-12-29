#pragma once
// The display's own refreshes, as native_phase_lock follows them on band3's
// SDL_gpu present (vblank_clock.h): which of the graphics card's scanouts
// shows band3's window, and when the next refresh is. Pure, for the unit
// tests.

#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace band3::render::vblank {

// one picture a graphics card is sending to a display now (a DRM CRTC with a
// mode set)
struct Scanout {
    // its card's device (an open file), and its place among that card's CRTCs
    int device = -1;
    uint32_t pipe = 0;
    uint32_t width = 0, height = 0;
    double hz = 0;
};

// the display the window is on, as SDL tells it; 0 where it can't
struct WindowDisplay {
    uint32_t width = 0, height = 0;
    double hz = 0;
};

// The scanout that shows `window`'s display, or nothing when that can't be
// told: a wrong one would steer the frames to another display's refreshes.
// The only one lit, whatever the window thinks its display is (under gamescope,
// Game Mode's, that's a display of gamescope's own). With several, the only
// one of the window's display's size, turned or not, and rate.
inline std::optional<size_t> PickScanout(const std::vector<Scanout>& lit,
                                         const WindowDisplay& window) {
    if (lit.size() == 1) return 0;
    std::optional<size_t> found;
    for (size_t i = 0; i < lit.size(); i++) {
        const Scanout& s = lit[i];
        const bool size = (s.width == window.width && s.height == window.height) ||
                          (s.width == window.height && s.height == window.width);
        // SDL's rate can be a rounded one (59.96 for 60.00 under Xwayland)
        if (!size || !(window.hz > 0) || std::abs(s.hz - window.hz) > 0.01 * window.hz) continue;
        if (found) return std::nullopt;
        found = i;
    }
    return found;
}

// The first refresh after `now_ns`, of a display that refreshed at `last_ns`
// and does so every `period_ns`. `last_ns` can be a little ahead of now, as
// the kernel tells a refresh from inside the blanking before it.
inline int64_t NextRefresh(int64_t last_ns, int64_t period_ns, int64_t now_ns) {
    if (period_ns <= 0 || last_ns > now_ns) return last_ns;
    return last_ns + ((now_ns - last_ns) / period_ns + 1) * period_ns;
}

// The share of a refresh before it by which a frame must be published for that
// refresh to show it: the window's draw on the GPU (1 to 2.4 ms on a Steam
// Deck at 1080p) and the desktop taking the window's newest picture for its
// own. 4.2 ms at 60 Hz. Steering to the refresh itself left a tenth of the
// frames finished under 2.5 ms before it.
inline constexpr int64_t kTakenShare = 4;

// The first time after `now_ns` that the display's next picture is settled:
// kTakenShare of a refresh before one
inline int64_t NextTaken(int64_t last_ns, int64_t period_ns, int64_t now_ns) {
    const int64_t before = period_ns / kTakenShare;
    return NextRefresh(last_ns, period_ns, now_ns + before) - before;
}

}  // namespace band3::render::vblank
