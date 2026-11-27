#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// projectM (libprojectM-4, LGPL 2.1), which plays MilkDrop presets, for the
// visualizer's milkdrop style (milkdrop.h). Loaded at run time, as FFmpeg is
// (ffmpeg_api.h): band3's own beside it (cmake/projectm.cmake), else the
// system's, so band3 starts without it. Only its C API's functions are
// declared here, so building band3 doesn't need its headers.
//
// Two of them are newer than projectM 4.1 and optional: rendering into a
// framebuffer of band3's (else its picture goes to the context's own
// surface), and setting each frame's time (else projectM's own clock runs).

namespace band3::video {

struct ProjectmApi {
    using Handle = void*;
    // projectm_channels: 1 mono, 2 stereo (interleaved)
    using SwitchFailed = void (*)(const char* preset_filename, const char* message, void* user);

    Handle (*create)();
    void (*destroy)(Handle);
    void (*load_preset_file)(Handle, const char* filename, bool smooth);
    void (*set_window_size)(Handle, size_t width, size_t height);
    void (*pcm_add_float)(Handle, const float* samples, unsigned int count, int channels);
    unsigned int (*pcm_get_max_samples)();
    void (*opengl_render_frame)(Handle);
    void (*set_preset_locked)(Handle, bool);
    void (*set_preset_duration)(Handle, double seconds);
    void (*set_hard_cut_enabled)(Handle, bool);
    void (*set_soft_cut_duration)(Handle, double seconds);
    void (*set_beat_sensitivity)(Handle, float);
    void (*set_fps)(Handle, int32_t);
    void (*set_aspect_correction)(Handle, bool);
    void (*set_preset_switch_failed_event_callback)(Handle, SwitchFailed, void* user);
    // optional: null in projectM 4.1
    void (*opengl_render_frame_fbo)(Handle, uint32_t framebuffer);
    void (*set_frame_time)(Handle, double seconds_since_first_frame);
    void (*set_texture_search_paths)(Handle, const char** paths, size_t count);
};

// the library's functions; null, with why in `error`, without it (tried once)
const ProjectmApi* LoadProjectm(std::string& error);

}
