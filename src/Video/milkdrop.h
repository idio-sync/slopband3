#pragma once

#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "src/Video/gl_offscreen.h"
#include "src/Video/projectm_api.h"
#include "src/Video/visualizer_palette.h"

// The visualizer's milkdrop style: MilkDrop presets played by projectM
// (projectm_api.h) in an OpenGL context of the visualizer's thread
// (gl_offscreen.h), at twice the look's size and shrunk to it, fed the game's
// mix as it plays and stepped by the song's clock (so a pause holds it).
// What it draws then goes through the looks' shared finish
// (visualizer_styles.h): the highways dimmed, the flash limit. For the
// visualizer's thread only.

namespace band3::visualizer {

class Milkdrop {
public:
    Milkdrop();
    ~Milkdrop();

    // projectM and its context made, the first time; false with why, then and after
    bool Ready(std::string& error);
    // "projectM 4.2, EGL (surfaceless): ...", once Ready
    const std::string& Describe() const { return describe_; }

    // A frame of `preset` (switched to with a blend from the last, or cut to
    // the first time) at song time t, from `pcm` (the mix's stereo frames at
    // 48 kHz since the last frame), into `out` at w x h. False when it
    // couldn't be drawn.
    bool Render(const std::filesystem::path& preset, const std::vector<std::filesystem::path>& textures,
                double t, std::span<const float> pcm, int w, int h, std::vector<Rgb>& out);

    // the presets that failed to load, or ran too slowly, this session (their
    // paths as Render was given them)
    bool Bad(const std::filesystem::path& preset) const;

private:
    static void Failed(const char* preset, const char* message, void* self);

    const video::ProjectmApi* api_ = nullptr;
    std::unique_ptr<video::OffscreenGl> gl_;
    void* pm_ = nullptr;
    bool tried_ = false;
    std::string error_, describe_;
    std::filesystem::path shown_;
    std::set<std::filesystem::path> bad_;
    // projectM's clock: the song's, never going back
    double clock_ = 0, last_t_ = 0;
    bool started_ = false;
    // the preset's drawing time, to pass over one too slow for the frame
    int timed_frames_ = 0;
    double timed_ms_ = 0;
    int pm_w_ = 0, pm_h_ = 0;
    std::vector<uint8_t> rgba_;
};

}
