// native_fsr: AMD FidelityFX Super Resolution 1 (ffx/ffx_fsr1.h, MIT; see
// ffx/LICENSE.txt), scaling the picture native_max_height capped up to the
// window. Two passes, each with post.hlsl's VSFullscreen:
//
// - PSFsrEasu, EASU: the graded picture (gamma.hlsl's output, perceptual
//   8-bit values as EASU wants) scaled up to the output's size, an
//   edge-adaptive 12-tap filter from four gathers
// - PSFsrRcas, RCAS: EASU's output sharpened in place of its size, into the
//   window's output
//
// The constants (FsrEasuCon, FsrRcasCon) are made on the CPU by gpu_view.cpp's
// FsrEasuConstants and FsrRcasConstants. The 32-bit path (FSR_EASU_F,
// FSR_RCAS_F): the 16-bit one needs shader model 6.2.
//
// Registers follow SDL_gpu's layout as post.hlsl's do: pixel resources in
// space2, pixel uniforms in space3.
//
// tools/shaders/build_shaders.py compiles it into fsr_shaders.gen.h; rerun it
// after changing this file. gpu_view.cpp draws these only where the header
// has the active backend's bytes (a --spirv-only run leaves the DXBC empty).

#ifdef __spirv__
#define VK_BINDING(n, set) [[vk::binding(n, set)]]
#define VK_SAMPLER [[vk::combinedImageSampler]]
#else
#define VK_BINDING(n, set)
#define VK_SAMPLER
#endif

// t0: EASU's the graded picture, RCAS's EASU's output; linear clamp (EASU
// gathers, RCAS loads)
VK_SAMPLER VK_BINDING(0, 2) Texture2D<float4> color_tex : register(t0, space2);
VK_SAMPLER VK_BINDING(0, 2) SamplerState color_sampler : register(s0, space2);

// one block for both entry points (gpu_view.cpp's FsrUniforms): EASU's
// con0-con3, RCAS's con in con0
VK_BINDING(0, 3) cbuffer FsrUniforms : register(b0, space3) {
    uint4 con0;
    uint4 con1;
    uint4 con2;
    uint4 con3;
};

#define A_GPU 1
#define A_HLSL 1
#include "ffx/ffx_a.h"

#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return color_tex.GatherRed(color_sampler, p); }
AF4 FsrEasuGF(AF2 p) { return color_tex.GatherGreen(color_sampler, p); }
AF4 FsrEasuBF(AF2 p) { return color_tex.GatherBlue(color_sampler, p); }

#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return color_tex.Load(int3(p, 0)); }
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}

#include "ffx/ffx_fsr1.h"

struct FsrIn {
    float4 pos : SV_Position;
};

float4 PSFsrEasu(FsrIn i) : SV_Target0 {
    AF3 c;
    FsrEasuF(c, AU2(i.pos.xy), con0, con1, con2, con3);
    return float4(c, 1.0);
}

float4 PSFsrRcas(FsrIn i) : SV_Target0 {
    AF1 r, g, b;
    FsrRcasF(r, g, b, AU2(i.pos.xy), con0);
    return float4(r, g, b, 1.0);
}
