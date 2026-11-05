#pragma once
#include <cstdint>

// The performance log (perf_log): while it's on, band3 writes a line a second
// to logs/perf-<date>-<time>.csv beside the executable, so a session played
// away from the harness (Game Mode on a Steam Deck) can be looked at later:
// the window's paints and the native picture's repeated and skipped frames,
// the game's frame times, the frame cap, the native renderer's worker and GPU
// times, and on Linux the process's busiest threads, the CPU (all cores and
// the busiest core), the GPU's clock, load, power and temperature, the
// battery and the memory in use. Its first lines (#) say what ran: the build,
// the command line, band3.toml, the display and the environment (gamescope,
// Steam). A second in which a frame was repeated or skipped or the game ran
// long also writes its frames and paints, and the second before's, to
// perf-<date>-<time>-frames.csv (every second's with
// BAND3_PERF_LOG_ALL_FRAMES=1). tools/perf_log_summary.py reads both.
//
// The callers' notes cost an atomic load while it's off. A thread samples the
// GPU every 100 ms and writes each second, flushing as it goes, since closing
// the window ends the process without a shutdown.

namespace band3::perf_log {

// whether it's logging now; any thread
bool On();

// From native_view.cpp's NotePaint, on the UI thread: a paint of the window;
// with `native`, showing frame `serial` (0 none) the game presented at
// presented_ns. Steady-clock ns.
void Paint(int64_t now_ns, bool native, uint64_t serial, int64_t presented_ns);

// From native_view.cpp, a new frame the native renderer handed the window:
// the game's Present, the worker taking it, its submission, the GPU done and
// its publishing (steady-clock ns, 0 unknown), the worker's ms, and the
// game's thread's (the game's frame and capture's part of it)
struct Frame {
    uint64_t frame = 0;
    int kind = 0;  // FrameKind: world, post, between, full
    int64_t presented = 0, taken = 0, submitted = 0, done = 0, published = 0;
    float worker_ms = 0, plan_ms = 0, upload_ms = 0, record_ms = 0, submit_ms = 0, wait_ms = 0;
    float game_ms = 0, capture_ms = 0;
    uint32_t draws = 0;
    // a camera cut (CameraCuts), and what the frame's new content cost the
    // worker: decoding it, the world passes before the frame, the walk
    // placing it, texture passes drawn, textures and meshes sent (KB),
    // textures and meshes drawn for the first time, render targets made
    // and texture arrays made or grown
    bool cut = false;
    float decode_ms = 0, pre_ms = 0, walk_ms = 0;
    uint32_t passes = 0, texture_kb = 0, mesh_kb = 0, textures_first = 0, meshes_first = 0;
    uint32_t targets_made = 0, arrays_grown = 0;
    // with native_gpu_timestamps, the GPU's ms by part (gpu_timing_model.h):
    // the world, texture passes (and their blurs and mips), post-processing
    // (the resolve's copies through the composite), the overlay to the
    // output (its start, draws, resolve, gamma and readback); -1 untimed
    float gpu_world = -1, gpu_passes = -1, gpu_post = -1, gpu_overlay = -1;
};
void FrameDrawn(const Frame& f);

// the UIScreen up (rb3e_events.cpp's PresenceMgr::UpdatePresence); any thread
void SetScreen(const char* name);

// at startup, after the settings load: starts the thread, which opens a log
// whenever perf_log turns on and closes it when it turns off
void Start();
void Stop();

}  // namespace band3::perf_log
