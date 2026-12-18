#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

// native_fsr's arithmetic, apart from the GPU: when the native renderer
// scales its picture up to the window with FSR 1 (shaders/fsr.hlsl), and the
// constants its two passes read, as AMD's ffx_fsr1.h makes them on the CPU
// (FsrEasuCon, FsrRcasCon; shaders/ffx/LICENSE.txt). gpu_view.cpp pushes
// FsrUniforms to each pass; native_view.cpp's UpscaleTo decides.

namespace band3::render::fsr {

// fsr.hlsl's FsrUniforms: EASU's con0-con3; RCAS's con in con[0]
struct Uniforms {
    uint32_t con[4][4] = {};
};
static_assert(sizeof(Uniforms) == 64);

// Whether a picture `picture_w` x `picture_h` is scaled up to a window
// `window_w` x `window_h` with FSR: only smaller each way (a capped or
// render-scaled picture, never a supersampled one, which the presenter
// scales down)
inline bool Upscales(uint32_t picture_w, uint32_t picture_h, uint32_t window_w,
                     uint32_t window_h) {
    return picture_w && picture_h && picture_w < window_w && picture_h < window_h;
}

// native_fsr_sharpness's percent as RCAS's stops: 100 is 0 stops, its
// sharpest; each 50 less one stop, halving it
inline float SharpnessStops(int32_t percent) {
    return float(100 - std::clamp(percent, 0, 100)) / 50.0f;
}

// FsrEasuCon for a whole `in_w` x `in_h` picture (no smaller viewport within
// it) scaled to `out_w` x `out_h`
inline Uniforms EasuConstants(uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h) {
    const float iw = float(in_w), ih = float(in_h);
    const float rw = 1.0f / float(out_w), rh = 1.0f / float(out_h);
    const float riw = 1.0f / iw, rih = 1.0f / ih;
    auto b = [](float f) { return std::bit_cast<uint32_t>(f); };
    Uniforms u;
    // an output pixel's position to the input's
    u.con[0][0] = b(iw * rw);
    u.con[0][1] = b(ih * rh);
    u.con[0][2] = b(0.5f * iw * rw - 0.5f);
    u.con[0][3] = b(0.5f * ih * rh - 0.5f);
    // the input's pixel position to its uv, and the gathers' centres
    u.con[1][0] = b(riw);
    u.con[1][1] = b(rih);
    u.con[1][2] = b(1.0f * riw);
    u.con[1][3] = b(-1.0f * rih);
    u.con[2][0] = b(-1.0f * riw);
    u.con[2][1] = b(2.0f * rih);
    u.con[2][2] = b(1.0f * riw);
    u.con[2][3] = b(2.0f * rih);
    u.con[3][0] = b(0.0f * riw);
    u.con[3][1] = b(4.0f * rih);
    return u;
}

// FsrRcasCon for `stops` (0 its sharpest, each 1 halving it). con[0][1], the
// 16-bit path's packed halves, is left 0: fsr.hlsl is the 32-bit path.
inline Uniforms RcasConstants(float stops) {
    Uniforms u;
    u.con[0][0] = std::bit_cast<uint32_t>(std::exp2(-std::max(stops, 0.0f)));
    return u;
}

}  // namespace band3::render::fsr
