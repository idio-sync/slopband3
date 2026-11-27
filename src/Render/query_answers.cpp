#include "src/Render/query_answers.h"

#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <bit>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "generated/band3_init.h"
#include "src/Render/flare_tests.h"
#include "src/Render/query_coverage.h"
#include "src/settings.h"

// See query_answers.h.
//
// D3DQuery_Issue (sub_828590C0; its only callers are
// DxRndOcclusionQueryMgr::OnBeginQuery and OnEndQuery): r3 the query, r4
// D3DISSUE_BEGIN (2) and/or D3DISSUE_END (1). Type at +4, 9 occlusion (as
// D3DQuery_GetData reads it, query_log.cpp).

extern "C" void __imp__rex_sub_828590C0(PPCContext& ctx, uint8_t* base);

namespace band3::render {
namespace {

constexpr uint32_t kIssueEnd = 1, kIssueBegin = 2;
constexpr uint32_t kQueryType = 4;
constexpr uint32_t kQueryTypeOcclusion = 9;
// TheRnd's screen size, the target DoPointTests draws into with the viewport
// off and RndFlare::CalcRect sizes the area rect by (scene_capture.cpp's
// kDrawModeHolder, kRnd_Width, kRnd_Height)
constexpr uint32_t kTheRndHolder = 0x82C76B68;
constexpr uint32_t kRnd_Width = 0x3c;
constexpr uint32_t kRnd_Height = 0x40;
// RB3 draws a point or a 4-vertex strip; more is someone else's draw
constexpr uint32_t kMaxVertices = 64;
constexpr uint32_t kMaxTargetSide = 16384;

// the query open on this thread, between its begin and end; with
// native_flare_occlusion, the box its draws cover and their depth
struct OpenQuery {
    uint32_t query = 0;
    uint64_t pixels = 0;
    bool countable = true;
    bool boxed = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, z = 0;
    uint32_t width = 0, height = 0;
};
thread_local OpenQuery t_open;

// each query's count at its last end, and (native_flare_occlusion) its
// test's place among its frame's and its middle; a begin forgets it. RB3 has
// at most 512 queries (DxRndOcclusionQueryMgr's 256 x 2).
struct Answer {
    uint32_t pixels = 0;
    bool tested = false;
    bool point = false;
    uint32_t index = 0;
    float cx = 0, cy = 0;
};
std::mutex g_mutex;
std::unordered_map<uint32_t, Answer> g_answers;
std::atomic<bool> g_logged{false};

// native_flare_occlusion: the tests drawn since TakeFlareTests (the game's
// render thread), and the newest frame's the GPU measured, by place
std::vector<FlareTest> g_pending;
struct Measured {
    float cx = 0, cy = 0, visible = 1;
};
std::vector<Measured> g_measured;
std::atomic<bool> g_flare_logged{false};
// a test matches the one measured in its place within this many pixels of
// where that one was (flares move with the camera between the two frames)
constexpr float kMatchPixels = 48;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

void Begin(uint32_t query) {
    {
        std::lock_guard lock(g_mutex);
        g_answers.erase(query);
    }
    t_open = {query, 0, true};
}

void End(uint32_t query) {
    const OpenQuery open = std::exchange(t_open, OpenQuery{});
    std::lock_guard lock(g_mutex);
    if (open.query != query || !open.countable) {
        g_answers.erase(query);
        return;
    }
    Answer a;
    a.pixels = uint32_t(std::min<uint64_t>(open.pixels, UINT32_MAX));
    if (open.boxed && REXCVAR_GET(native_flare_occlusion)) {
        FlareTest t;
        t.x0 = open.x0;
        t.y0 = open.y0;
        t.x1 = open.x1;
        t.y1 = open.y1;
        t.screen_w = float(open.width);
        t.screen_h = float(open.height);
        t.z = open.z;
        t.index = uint32_t(g_pending.size());
        // a frame without the native renderer to take them: kept to a bound
        if (g_pending.size() < 1024) g_pending.push_back(t);
        a.tested = true;
        a.point = open.x1 - open.x0 <= 1.0f && open.y1 - open.y0 <= 1.0f;
        a.index = t.index;
        a.cx = 0.5f * (open.x0 + open.x1);
        a.cy = 0.5f * (open.y0 + open.y1);
    }
    g_answers[query] = a;
}

}  // namespace

void NoteQueryIssue(uint8_t* base, uint32_t query, uint32_t flags) {
    if (!query || Load32(base, query + kQueryType) != kQueryTypeOcclusion) return;
    if (flags & kIssueBegin) Begin(query);
    if (flags & kIssueEnd) End(query);
}

bool QueryAnswersOn() { return REXCVAR_GET(native_query_sample_count) < 0; }

void NoteQueryDrawUp(uint8_t* base, uint32_t prim, uint32_t count, uint32_t data,
                     uint32_t stride) {
    OpenQuery& open = t_open;
    if (!open.query || !open.countable) return;
    const uint32_t rnd = Load32(base, kTheRndHolder);
    const uint32_t width = rnd ? Load32(base, rnd + kRnd_Width) : 0;
    const uint32_t height = rnd ? Load32(base, rnd + kRnd_Height) : 0;
    if (!data || stride < 8 || count > kMaxVertices || !width || !height ||
        width > kMaxTargetSide || height > kMaxTargetSide) {
        open.countable = false;
        return;
    }
    // x and y lead each vertex (DoPointTests' FVF 0x4042: x y z w, colour)
    QueryVertex v[kMaxVertices];
    for (uint32_t i = 0; i < count; i++) {
        v[i].x = std::bit_cast<float>(Load32(base, data + i * stride));
        v[i].y = std::bit_cast<float>(Load32(base, data + i * stride + 4));
    }
    const std::optional<uint64_t> pixels = DrawPixels(prim, {v, count}, width, height);
    if (pixels)
        open.pixels += *pixels;
    else
        open.countable = false;
    // the box it covers (a point its pixel) and its depth, for
    // native_flare_occlusion's test; one draw a query, as DoPointTests'
    if (!pixels || count == 0 || !REXCVAR_GET(native_flare_occlusion)) return;
    if (open.boxed || stride < 12) {
        open.boxed = false;
        return;
    }
    float x0 = v[0].x, y0 = v[0].y, x1 = v[0].x, y1 = v[0].y;
    for (uint32_t i = 1; i < count; i++) {
        x0 = std::min(x0, v[i].x);
        y0 = std::min(y0, v[i].y);
        x1 = std::max(x1, v[i].x);
        y1 = std::max(y1, v[i].y);
    }
    if (count == 1) {
        x0 -= 0.5f;
        y0 -= 0.5f;
        x1 = x0 + 1.0f;
        y1 = y0 + 1.0f;
    }
    const float z = std::bit_cast<float>(Load32(base, data + 8));
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1) ||
        !std::isfinite(z))
        return;
    open.boxed = true;
    open.x0 = x0;
    open.y0 = y0;
    open.x1 = x1;
    open.y1 = y1;
    open.z = z;
    open.width = width;
    open.height = height;
}

std::vector<FlareTest> TakeFlareTests() {
    std::lock_guard lock(g_mutex);
    std::vector<FlareTest> out;
    out.swap(g_pending);
    if (!REXCVAR_GET(native_flare_occlusion) && !g_measured.empty()) g_measured.clear();
    return out;
}

void SetFlareResults(std::span<const FlareTest> tests, std::span<const float> visible) {
    std::vector<Measured> m(std::min(tests.size(), visible.size()));
    for (size_t i = 0; i < m.size(); i++) {
        m[i].cx = 0.5f * (tests[i].x0 + tests[i].x1);
        m[i].cy = 0.5f * (tests[i].y0 + tests[i].y1);
        m[i].visible = std::clamp(visible[i], 0.0f, 1.0f);
    }
    {
        std::lock_guard lock(g_mutex);
        g_measured.swap(m);
    }
    if (!g_flare_logged.exchange(true))
        REXLOG_INFO("native_flare_occlusion: the lens flares' tests measured against the "
                    "native renderer's depth ({} in the first frame)",
                    tests.size());
}

float FlareDepth(float z, float cam_near, float cam_far, float zrange0, float zrange1) {
    // DxCam::ProjectZ: f = (w - n) / w * F / (F - n) * (z1 - z0) + z0, then
    // 1 - f (TheDxRnd's reversed z); the native renderer keeps kNearW / w
    constexpr float kNearW = 1e-3f;
    if (!(cam_near > 0) || !(cam_far > cam_near) || !(zrange1 > zrange0)) return 0;
    const float f = 1.0f - z;
    const float t = (f - zrange0) / (zrange1 - zrange0);
    const float a = t * (cam_far - cam_near) / cam_far;  // (w - n) / w
    if (!(a < 1.0f)) return 0;                            // at infinity
    const float w = cam_near / (1.0f - a);
    return w > 0 ? kNearW / w : 0;
}

void NoteQueryOtherDraw() {
    if (t_open.query) t_open.countable = false;
}

std::optional<uint32_t> ApplyQueryAnswer(uint8_t* base, uint32_t query, uint32_t data,
                                         uint32_t size, uint32_t hr) {
    if (hr != 0 || !query || !data || size < 4 || !QueryAnswersOn()) return std::nullopt;
    uint32_t answer;
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_answers.find(query);
        if (it == g_answers.end()) return std::nullopt;
        const Answer& a = it->second;
        answer = a.pixels;
        // native_flare_occlusion: scaled by the share the newest measured
        // frame found for the test in this one's place, if it was near here
        if (a.tested && a.index < g_measured.size()) {
            const Measured& m = g_measured[a.index];
            if (std::fabs(m.cx - a.cx) <= kMatchPixels && std::fabs(m.cy - a.cy) <= kMatchPixels)
                answer = a.point ? (m.visible > 0 ? answer : 0)
                                 : uint32_t(std::lround(double(answer) * m.visible));
        }
    }
    const uint32_t gpu = Load32(base, data);
    Store32(base, data, answer);
    if (!g_logged.exchange(true))
        REXLOG_INFO("occlusion queries: answered with the pixels their draws cover, this one "
                    "{} (the GPU's {}); native_query_sample_count 0 or more for the GPU's",
                    answer, gpu);
    return gpu;
}

}  // namespace band3::render

// D3DQuery_Issue
extern "C" REX_FUNC(rex_sub_828590C0) {
    band3::render::NoteQueryIssue(base, ctx.r3.u32, ctx.r4.u32);
    __imp__rex_sub_828590C0(ctx, base);
}
