// The CRT output's picture (src/Render/crt_output.h): the finished frame, a
// part of it (`src`, u0 v0 u1 v1), scaled into its place in the CRT's 720 x
// 480 (`dst`, x y w h in pixels), black around it, with post.hlsl's
// VSFullscreen. Scaling down, each pixel is the mean of taps.x by taps.y
// bilinear samples across its footprint in the frame (a box filter), so the
// 720 or 1440 lines of a frame don't alias into the CRT's 480. The flicker
// filter and the fields are done on the CPU (crt_picture.h's PackField).
//
// Registers follow SDL_gpu's layout as post.hlsl's do: pixel resources in
// space2, pixel uniforms in space3.
//
// tools/shaders/build_shaders.py compiles it into crt_shaders.gen.h; rerun it
// after changing this file.

#ifdef __spirv__
#define VK_BINDING(n, set) [[vk::binding(n, set)]]
#define VK_SAMPLER [[vk::combinedImageSampler]]
#else
#define VK_BINDING(n, set)
#define VK_SAMPLER
#endif

VK_SAMPLER VK_BINDING(0, 2) Texture2D<float4> color_tex : register(t0, space2);
VK_SAMPLER VK_BINDING(0, 2) SamplerState color_sampler : register(s0, space2);

VK_BINDING(0, 3) cbuffer CrtUniforms : register(b0, space3) {
    float4 dst;   // x y w h, pixels of the CRT's picture
    float4 src;   // u0 v0 u1 v1 of the frame
    uint4 taps;   // x y: samples across and down each pixel
};

struct CrtIn {
    float4 pos : SV_Position;
};

float4 PSCrtScale(CrtIn i) : SV_Target0 {
    const float2 t = (i.pos.xy - dst.xy) / dst.zw;
    if (any(t < 0.0) || any(t >= 1.0)) return float4(0.0, 0.0, 0.0, 1.0);
    const float2 uv = lerp(src.xy, src.zw, t);
    // one CRT pixel's footprint in the frame's uv
    const float2 foot = (src.zw - src.xy) / dst.zw;
    const uint2 n = max(taps.xy, uint2(1, 1));
    float3 sum = 0.0;
    [loop] for (uint y = 0; y < n.y; y++) {
        [loop] for (uint x = 0; x < n.x; x++) {
            const float2 at = uv + foot * ((float2(x, y) + 0.5) / float2(n) - 0.5);
            sum += color_tex.SampleLevel(color_sampler, at, 0).rgb;
        }
    }
    return float4(sum / float(n.x * n.y), 1.0);
}
