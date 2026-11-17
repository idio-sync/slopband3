#pragma once
#include <cstdint>

// What band3 takes of the computer, for the FPS counter's Detailed style
// (src/Launcher/ui/fps_counter.h): its CPU and memory, and the GPU's work and
// memory. Sampled once a second on a thread of its own, which runs only
// while something keeps asking (Latest), so it costs nothing with the counter
// off or Simple.
//
// Windows: the process's CPU time and working set, and its GPU engines'
// utilisation and GPU memory from the GPU performance counters Task Manager
// reads (PDH's "GPU Engine" and "GPU Process Memory"). Linux: /proc/self's
// CPU time and resident memory, and the GPU's busy percentage and memory in
// use from amdgpu's sysfs (the whole GPU's, not band3's alone).

namespace band3::resources {

struct Stats {
    // band3's CPU time over the last second, as a percentage of every core's
    // (Task Manager's); -1 unknown
    double cpu_percent = -1;
    // band3's memory in use (working set, resident); 0 unknown
    uint64_t ram_bytes = 0;
    // the GPU's busiest engine (Windows: band3's work on it; Linux: the
    // GPU's), as a percentage; -1 unknown
    double gpu_percent = -1;
    // GPU memory in use, dedicated and shared together, as Task Manager's GPU
    // memory has it: an integrated GPU (a laptop's, the Steam Deck's) keeps
    // almost all of it in shared system memory. Windows: band3's; Linux: the
    // GPU's (VRAM and GTT). 0 unknown
    uint64_t gpu_memory_bytes = 0;
};

// The last second's sample (everything unknown until the first), and keeps
// the sampler running for a few seconds more; any thread
Stats Latest();

}  // namespace band3::resources
