#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The FPS counter (debug_overlay) apart from drawing it (fps_counter.h): its
// two styles, the corner it sits in, the colour its game rate takes against
// the rate the game should hold, and its lines' text. No ImGui.

namespace band3::launcher::ui {

// fps_counter_style: just the game's rate, or every line
enum class FpsCounterStyle { kSimple, kDetailed };
// "detailed" is Detailed, anything else Simple
FpsCounterStyle FpsCounterStyleFrom(std::string_view setting);

// fps_counter_corner
enum class ScreenCorner { kTopLeft, kTopRight, kBottomLeft, kBottomRight };
// top_left, top_right, bottom_left, bottom_right; anything else top left
ScreenCorner ScreenCornerFrom(std::string_view setting);

// where a box `box_w` by `box_h` goes in a display `display_w` by
// `display_h`: its top-left, `margin` in from the corner's two edges
struct BoxOrigin {
    float x = 0;
    float y = 0;
};
BoxOrigin CornerBoxOrigin(ScreenCorner corner, float display_w, float display_h, float box_w,
                          float box_h, float margin);

// What the counter shows, measured by Band3App's dialog
struct FpsReading {
    // the game's Presents a second: what the frame cap paces, and hit timing follows
    double game_fps = 0;
    // the rate the game should hold (the cap's, or the console's 60)
    double target_fps = 0;
    // the window's paints a second, which the display's refresh holds back
    double window_fps = 0;
    // how long a frame waits to be shown (native renderer), 0 while unknown
    double latency_ms = 0;
    // Detailed's computer lines (src/resource_stats.h): band3's CPU (a
    // percentage of every core's) and memory, the GPU's load and
    // memory. -1 or 0 unknown; with `resources` false there's no such group.
    bool resources = false;
    double cpu_percent = -1;
    uint64_t ram_bytes = 0;
    double gpu_percent = -1;
    uint64_t gpu_memory_bytes = 0;
};

// How the game's rate stands against its target: holding it (at least 95%),
// short of it (at least 80%), or well short. Holding while either is unknown.
enum class FpsHealth { kHolding, kShort, kWellShort };
FpsHealth HealthFor(double fps, double target);

// Simple's number: the game's rate, whole ("120"); "--" while unknown
std::string SimpleFpsText(double fps);

// Detailed's lines, top to bottom: a caps label and its value. The game's
// line comes first, and is the one coloured by HealthFor; TO SCREEN only
// while the latency is known. Then, with `resources`, the computer's: CPU
// and RAM ("--" until the first sample), GPU and GPU memory only once known (a GPU
// the platform can't read has neither), the first of them starting a group.
struct FpsLine {
    std::string label;
    std::string value;
    // a gap and a rule above it
    bool group_start = false;
};
std::vector<FpsLine> DetailedFpsLines(const FpsReading& reading);

}  // namespace band3::launcher::ui
