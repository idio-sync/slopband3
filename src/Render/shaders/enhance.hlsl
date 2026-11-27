// The native renderer's own picture enhancements, which RB3 doesn't draw,
// with post.hlsl's VSFullscreen: PSFxaa (native_fxaa), edge smoothing over
// the venue's finished picture before the HUD goes over it, and PSFlareTest
// (native_flare_occlusion, flare_tests.h), the lens flares' visibility tests
// against the world's depth.
//
// Registers follow SDL_gpu's layout as post.hlsl's do: pixel resources in
// space2, pixel uniforms in space3.
//
// tools/shaders/build_shaders.py compiles it into enhance_shaders.gen.h;
// rerun it after changing this file. gpu_view.cpp draws these only once that
// header exists (BAND3_ENHANCE_SHADERS).

#ifdef __spirv__
#define VK_BINDING(n, set) [[vk::binding(n, set)]]
#define VK_SAMPLER [[vk::combinedImageSampler]]
#else
#define VK_BINDING(n, set)
#define VK_SAMPLER
#endif

// t0 the picture (PSFxaa) or the world's depth (PSFlareTest: kNearW / w,
// 0 where nothing drew, in .r), linear clamp
VK_SAMPLER VK_BINDING(0, 2) Texture2D<float4> color_tex : register(t0, space2);
VK_SAMPLER VK_BINDING(0, 2) SamplerState color_sampler : register(s0, space2);

static const uint kMaxFlareTests = 64u;

// one block for every entry point (gpu_view.cpp's EnhanceUniforms)
VK_BINDING(0, 3) cbuffer EnhanceUniforms : register(b0, space3) {
    float4 target;  // w, h, 1 / w, 1 / h: the picture's (PSFlareTest: the depth's)
    // x the sub-pixel blend's strength (0..1), y the edge threshold (of the
    // neighbourhood's brightest luma), z the threshold's floor
    float4 fxaa;
    // x the tests (PSFlareTest draws one pixel each, in a row)
    float4 flare_info;
    // each test's pixels in the picture, [x0, x1) x [y0, y1) (SV_Position's
    // pixel edges), and in .x the depth the flare is at (kNearW / w)
    float4 flare_rect[kMaxFlareTests];
    float4 flare_depth[kMaxFlareTests];
};

struct EnhanceIn {
    float4 pos : SV_Position;
};

// the picture's values are display values (gamma-encoded): their luma as
// they are, as FXAA takes it
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float LumaAt(float2 uv) { return Luma(color_tex.SampleLevel(color_sampler, uv, 0.0).rgb); }

// FXAA (after Timothy Lottes' FXAA 3.11, its quality path): where the
// neighbourhood's contrast passes the threshold, the edge's direction from the
// 3x3's second differences, its two ends searched for along it (up to 11 taps
// each way, growing), and the pixel blended across the edge by how near it is
// to the nearer end, or by the 3x3's sub-pixel contrast if that's more. Alpha
// is the pixel's own: the post buffer keeps it for the next frame's trails.
float4 PSFxaa(EnhanceIn i) : SV_Target0 {
    const float2 rcp = target.zw;
    const float2 uv = i.pos.xy * rcp;
    const float4 middle = color_tex.SampleLevel(color_sampler, uv, 0.0);
    const float lM = Luma(middle.rgb);
    const float lN = LumaAt(uv + float2(0.0, -rcp.y));
    const float lS = LumaAt(uv + float2(0.0, rcp.y));
    const float lE = LumaAt(uv + float2(rcp.x, 0.0));
    const float lW = LumaAt(uv + float2(-rcp.x, 0.0));
    const float lMax = max(max(max(lN, lS), max(lE, lW)), lM);
    const float lMin = min(min(min(lN, lS), min(lE, lW)), lM);
    const float range = lMax - lMin;
    if (range < max(fxaa.z, lMax * fxaa.y)) return middle;

    const float lNW = LumaAt(uv + float2(-rcp.x, -rcp.y));
    const float lNE = LumaAt(uv + float2(rcp.x, -rcp.y));
    const float lSW = LumaAt(uv + float2(-rcp.x, rcp.y));
    const float lSE = LumaAt(uv + float2(rcp.x, rcp.y));

    // sub-pixel aliasing: the pixel against its 3x3's (weighted) mean
    const float mean = (2.0 * (lN + lS + lE + lW) + lNW + lNE + lSW + lSE) / 12.0;
    const float sub = saturate(abs(mean - lM) / range);
    const float sub_smooth = (3.0 - 2.0 * sub) * sub * sub;
    const float sub_blend = sub_smooth * sub_smooth * fxaa.x;

    // a horizontal edge (rows differ) or a vertical one (columns differ)
    const float edge_h = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lW + lE - 2.0 * lM) +
                         abs(lSW + lSE - 2.0 * lS);
    const float edge_v = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lN + lS - 2.0 * lM) +
                         abs(lNE + lSE - 2.0 * lE);
    const bool horizontal = edge_h >= edge_v;

    // across the edge: toward the side that differs more
    const float l_pos = horizontal ? lS : lE;
    const float l_neg = horizontal ? lN : lW;
    const float g_pos = abs(l_pos - lM);
    const float g_neg = abs(l_neg - lM);
    const bool neg_side = g_neg >= g_pos;
    const float gradient = max(g_pos, g_neg);
    const float l_other = neg_side ? l_neg : l_pos;
    const float across = (horizontal ? rcp.y : rcp.x) * (neg_side ? -1.0 : 1.0);

    // the edge itself, half a pixel across, and the step along it
    float2 edge_uv = uv;
    if (horizontal) edge_uv.y += 0.5 * across;
    else edge_uv.x += 0.5 * across;
    const float2 along = horizontal ? float2(rcp.x, 0.0) : float2(0.0, rcp.y);
    const float l_edge = 0.5 * (lM + l_other);
    const float g_scaled = 0.25 * gradient;

    // each way along until the luma leaves the edge's
    float2 p_uv = edge_uv + along;
    float2 n_uv = edge_uv - along;
    float p_delta = LumaAt(p_uv) - l_edge;
    float n_delta = LumaAt(n_uv) - l_edge;
    bool p_done = abs(p_delta) >= g_scaled;
    bool n_done = abs(n_delta) >= g_scaled;
    const float steps[10] = {1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0};
    [loop] for (uint k = 0; k < 10u; k++) {
        if (p_done && n_done) break;
        if (!p_done) {
            p_uv += along * steps[k];
            p_delta = LumaAt(p_uv) - l_edge;
            p_done = abs(p_delta) >= g_scaled;
        }
        if (!n_done) {
            n_uv -= along * steps[k];
            n_delta = LumaAt(n_uv) - l_edge;
            n_done = abs(n_delta) >= g_scaled;
        }
    }
    const float p_dist = horizontal ? p_uv.x - uv.x : p_uv.y - uv.y;
    const float n_dist = horizontal ? uv.x - n_uv.x : uv.y - n_uv.y;
    const bool nearer_neg = n_dist < p_dist;
    const float dist = min(p_dist, n_dist);
    const float span = p_dist + n_dist;
    // blended only toward an end whose luma goes the other way from the
    // middle's (else the pixel is the edge's far side, left as it is)
    const bool middle_below = lM - l_edge < 0.0;
    const bool good_end = ((nearer_neg ? n_delta : p_delta) < 0.0) != middle_below;
    const float edge_blend = good_end ? 0.5 - dist / span : 0.0;
    const float blend = max(edge_blend, sub_blend);

    float2 out_uv = uv;
    if (horizontal) out_uv.y += blend * across;
    else out_uv.x += blend * across;
    return float4(color_tex.SampleLevel(color_sampler, out_uv, 0.0).rgb, middle.a);
}

// A lens flare's test (DxRnd::DoPointTests' query, drawn with ZFunc GREATER
// against the world's reversed depth): the share of its pixels where nothing
// nearer than the flare drew. Up to 16 x 16 of them are sampled, spread
// evenly over its pixels in the picture; those off the picture aren't counted
// (the game's answer counts only those on its screen). One pixel each, test k
// at x = k.
float4 PSFlareTest(EnhanceIn i) : SV_Target0 {
    const uint k = uint(i.pos.x);
    if (k >= min(uint(flare_info.x), kMaxFlareTests)) return float4(0.0, 0.0, 0.0, 1.0);
    const float4 r = flare_rect[k];
    const float at = flare_depth[k].x;
    const int2 size_px = int2(target.xy);
    const int2 lo = max(int2(floor(r.xy)), int2(0, 0));
    const int2 hi = min(int2(ceil(r.zw)), size_px);
    if (any(hi <= lo)) return float4(0.0, 0.0, 0.0, 1.0);
    const int2 span = hi - lo;
    const int2 n = min(span, int2(16, 16));
    uint visible = 0u;
    [loop] for (int y = 0; y < n.y; y++) {
        [loop] for (int x = 0; x < n.x; x++) {
            const int2 p = lo + int2((float2(x, y) + 0.5) * float2(span) / float2(n));
            // nearer is larger; nothing drew is 0
            if (color_tex.Load(int3(min(p, size_px - 1), 0)).r < at) visible++;
        }
    }
    return float4(float(visible) / float(n.x * n.y), 0.0, 0.0, 1.0);
}
