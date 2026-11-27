// Hair and cloth physics on the console's clock (char_physics.h), and the
// per-poll filters timed as the console's polls were. console_hair_physics.
//
// RB3 tuned CharHair at one step per venue poll: 30 steps a second, each
// sized for 30 fps (CharHair::GetFPS), on a 60 Hz console showing a 30 fps
// venue. The step isn't the same simulation at another rate (inertia,
// friction, collisions and the length and torsion projections are per step),
// so polled more often, as band3 polls the venue up to every frame at higher
// frame caps and background_fps, the hair dragged and swung about twice as
// far. Here each CharHair keeps its own accumulator of unpaused game time and
// takes the console's steps (30 a second with the venue's post-processing, 60
// without, as the console did), and between steps draws its strands between
// the last two steps' poses in each strand root's parent's frame: the root
// follows the head exactly, the swing a step behind at most. CharSleeve is
// the same family and gets the same. CharLookAt's source filter (0.1 a poll)
// and CharIKHead's head filter (0.5 a poll) get the share the console's polls
// would have blended in the time.
//
// Offsets are the Xbox build's, from the generated code (the decomp's are
// the Wii's: Vector3 and Matrix3 are 16-byte aligned here).

#include "src/Hooks/char_physics.h"
#include "src/Hooks/char_physics_hooks.h"

#include <rex/platform/perf.h>
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <algorithm>
#include <bit>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include "generated/band3_init.h"
#include "src/Hooks/frame_pacing.h"
#include "src/Hooks/world_poll.h"
#include "src/settings.h"

namespace band3::char_physics {

thread_local uint32_t t_filter_dst = 0;
thread_local double t_filter_share = 0;

namespace {

// TaskMgr's timeline: DeltaSeconds is its seconds less the last frame's
constexpr uint32_t kTheTaskMgr = 0x82E051A0;
constexpr uint32_t kTaskMgr_Timeline = 40;
constexpr uint32_t kTimeline_Seconds = 16;
constexpr uint32_t kTimeline_LastSeconds = 20;
// RndPostProc::Current's, and its emulate_fps
constexpr uint32_t kCurrentPostProc = 0x82CC27F0;
constexpr uint32_t kPostProc_EmulateFps = 0x168;
// ProcCounter: frames into the world's period (graphics.cpp)
constexpr uint32_t kProcCounter_Count = 4;

// CharHair (its CharPollable, Poll's this, is +8)
constexpr uint32_t kHair_Pollable = 8;
constexpr uint32_t kHair_StrandsBegin = 48;
constexpr uint32_t kHair_StrandsEnd = 52;
constexpr uint32_t kHair_Reset = 64;
constexpr uint32_t kHair_Simulate = 68;
constexpr uint32_t kHair_Me = 80;  // its Character
constexpr uint32_t kStrandSize = 136;
constexpr uint32_t kStrand_Root = 12;
constexpr uint32_t kStrand_PointsBegin = 20;
constexpr uint32_t kStrand_PointsEnd = 24;
constexpr uint32_t kPointSize = 128;
constexpr uint32_t kPoint_Pos = 0;
constexpr uint32_t kPoint_LastZ = 48;
// Character
constexpr uint32_t kChar_PollState = 576;  // 1: kCharSyncObject
constexpr uint32_t kChar_MinLod = 496;
constexpr uint32_t kChar_Teleported = 592;
// RndTransformable
constexpr uint32_t kTrans_Parent = 16;
constexpr uint32_t kTrans_WorldXfm = 92;
constexpr uint32_t kTrans_Dirty = 156;
// CharSleeve (Poll's this)
constexpr uint32_t kSleeve_Sleeve = 16;
constexpr uint32_t kSleeve_TopSleeve = 28;
constexpr uint32_t kSleeve_Me = 100;
// the filters (Poll's this)
constexpr uint32_t kLookAt_SourceFilter = 100;
constexpr uint32_t kIKHead_HeadFilter = 72;
constexpr double kLookAtShare = 0.1;
constexpr double kIKHeadShare = 0.5;

// more objects than this and the side tables start over (venues come and go;
// destructors remove their own)
constexpr size_t kMaxObjects = 4096;

float LoadF(uint8_t* base, uint32_t addr) { return std::bit_cast<float>(REX_LOAD_U32(addr)); }
void StoreF(uint8_t* base, uint32_t addr, float v) { REX_STORE_U32(addr, std::bit_cast<uint32_t>(v)); }
Vec3 LoadV(uint8_t* base, uint32_t addr) {
    return {LoadF(base, addr), LoadF(base, addr + 4), LoadF(base, addr + 8)};
}
void StoreV(uint8_t* base, uint32_t addr, Vec3 v) {
    StoreF(base, addr, float(v.x));
    StoreF(base, addr + 4, float(v.y));
    StoreF(base, addr + 8, float(v.z));
}

// the game thread's frames whose clock moved
uint64_t g_frames = 0;

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve = 512) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

Xfm WorldXfm(PPCContext& ctx, uint8_t* base, uint32_t trans) {
    uint32_t xfm = trans + kTrans_WorldXfm;
    if (REX_LOAD_U8(trans + kTrans_Dirty) != 0) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = trans;
        RndTransformable__WorldXfm_Force(call, base);
        xfm = call.r3.u32;
    }
    Xfm out;
    for (int i = 0; i < 3; i++) out.m[i] = LoadV(base, xfm + 16 * i);
    out.v = LoadV(base, xfm + 48);
    return out;
}

void SetWorldXfm(PPCContext& ctx, uint8_t* base, uint32_t trans, const Xfm& x) {
    const uint32_t buf = (ctx.r1.u32 - 256) & ~15u;
    for (int i = 0; i < 3; i++) {
        StoreV(base, buf + 16 * i, x.m[i]);
        StoreF(base, buf + 16 * i + 12, 0);
    }
    StoreV(base, buf + 48, x.v);
    StoreF(base, buf + 60, 0);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = trans;
    call.r4.u64 = buf;
    RndTransformable__SetWorldXfm(call, base);
}

// a post-processing rate is set (RndPostProc::Current's emulate_fps)
bool HasPost(uint8_t* base) {
    const uint32_t pp = REX_LOAD_U32(kCurrentPostProc);
    return pp && LoadF(base, pp + kPostProc_EmulateFps) > 0;
}

double Hz() {
    const double hz = band3::pacing::GameHz();
    return hz > 0 ? hz : 60.0;
}

// How far apart the polls whose pose is drawn are, and whether this one's is:
// in a world drawn every few frames under even/odd rendering, its period, and
// the poll before a world-only frame (ProcCounter's count back at 0); else
// every poll, `frames` apart
void DrawnPolls(uint8_t* base, uint64_t frames, double& drawn_every, bool& drawn_now) {
    const double hz = Hz();
    const uint32_t period = band3::pacing::WorldPeriod();
    const uint32_t counter = band3::pacing::g_proc_counter.load(std::memory_order_relaxed);
    if (band3::world_poll::FramesSincePoll() > 0 && period >= 2 && counter) {
        drawn_every = period / hz;
        drawn_now = REX_LOAD_U32(counter + kProcCounter_Count) == 0;
        return;
    }
    drawn_every = (frames > 0 ? double(frames) : 1.0) / hz;
    drawn_now = true;
}

// an object's frames since its last poll (none for its first: 0, `first`)
struct FrameClock {
    uint64_t last = 0;
    bool seen = false;
    uint64_t Tick(bool& first) {
        first = !seen;
        const uint64_t frames = seen ? g_frames - last : 0;
        last = g_frames;
        seen = true;
        return frames;
    }
};

// ---- CharHair ----

struct HairState {
    FrameClock frames;
    StepClock clock;
    uint32_t points = 0;     // what the buffers were sized for
    std::vector<Vec3> prev;  // per point: position, then last z, in the root's parent's frame
    std::vector<Vec3> cur;
    bool have_cur = false;
    double alpha = 1;
};

std::unordered_map<uint32_t, HairState> g_hairs;

// stats for the log
uint64_t g_stat_polls = 0, g_stat_steps = 0, g_stat_draws = 0;
uint64_t g_stat_frames_at = 0;

uint32_t CountPoints(uint8_t* base, uint32_t hair) {
    const uint32_t begin = REX_LOAD_U32(hair + kHair_StrandsBegin);
    const uint32_t end = REX_LOAD_U32(hair + kHair_StrandsEnd);
    const uint32_t strands = end > begin ? (end - begin) / kStrandSize : 0;
    uint32_t points = 0;
    for (uint32_t i = 0; i < strands; i++) {
        const uint32_t s = begin + i * kStrandSize;
        const uint32_t pb = REX_LOAD_U32(s + kStrand_PointsBegin);
        const uint32_t pe = REX_LOAD_U32(s + kStrand_PointsEnd);
        if (pe > pb) points += (pe - pb) / kPointSize;
    }
    return points;
}

// fn(the strand root's parent's world transform, the point, its index) for
// every point of a strand whose root has a parent (the others aren't simulated)
template <typename Fn>
void ForEachPoint(PPCContext& ctx, uint8_t* base, uint32_t hair, Fn&& fn) {
    const uint32_t begin = REX_LOAD_U32(hair + kHair_StrandsBegin);
    const uint32_t end = REX_LOAD_U32(hair + kHair_StrandsEnd);
    const uint32_t strands = end > begin ? (end - begin) / kStrandSize : 0;
    uint32_t index = 0;
    for (uint32_t i = 0; i < strands; i++) {
        const uint32_t s = begin + i * kStrandSize;
        const uint32_t pb = REX_LOAD_U32(s + kStrand_PointsBegin);
        const uint32_t pe = REX_LOAD_U32(s + kStrand_PointsEnd);
        const uint32_t n = pe > pb ? (pe - pb) / kPointSize : 0;
        const uint32_t root = REX_LOAD_U32(s + kStrand_Root);
        const uint32_t parent = root ? REX_LOAD_U32(root + kTrans_Parent) : 0;
        if (parent) {
            const Xfm frame = WorldXfm(ctx, base, parent);
            for (uint32_t j = 0; j < n; j++) fn(frame, pb + j * kPointSize, index + j);
        }
        index += n;
    }
}

void Snapshot(PPCContext& ctx, uint8_t* base, uint32_t hair, HairState& st, std::vector<Vec3>& out) {
    out.assign(size_t(st.points) * 2, Vec3{});
    ForEachPoint(ctx, base, hair, [&](const Xfm& frame, uint32_t point, uint32_t i) {
        if (i >= st.points) return;
        out[2 * i] = ToLocal(frame, LoadV(base, point + kPoint_Pos));
        out[2 * i + 1] = DirToLocal(frame, LoadV(base, point + kPoint_LastZ));
    });
}

// Sets the strands' bones to the pose `alpha` of the way from prev to cur
// without touching the simulation: the drawn positions and z axes go into
// the points, SimulateZeroTime builds every bone from them and the roots as
// the game's paused hair does, and the points get their own back.
void DrawBetween(PPCContext& ctx, uint8_t* base, uint32_t hair, HairState& st, double alpha) {
    struct Saved {
        uint32_t point;
        uint32_t words[8];
    };
    static thread_local std::vector<Saved> saved;
    saved.clear();
    ForEachPoint(ctx, base, hair, [&](const Xfm& frame, uint32_t point, uint32_t i) {
        if (i >= st.points || 2 * i + 1 >= st.prev.size() || 2 * i + 1 >= st.cur.size()) return;
        Saved s{point, {}};
        for (int w = 0; w < 4; w++) {
            s.words[w] = REX_LOAD_U32(point + kPoint_Pos + 4 * w);
            s.words[4 + w] = REX_LOAD_U32(point + kPoint_LastZ + 4 * w);
        }
        saved.push_back(s);
        StoreV(base, point + kPoint_Pos, FromLocal(frame, Lerp(st.prev[2 * i], st.cur[2 * i], alpha)));
        StoreV(base, point + kPoint_LastZ,
               DirFromLocal(frame, Lerp(st.prev[2 * i + 1], st.cur[2 * i + 1], alpha)));
    });
    PPCContext call = CallContext(ctx);
    call.r3.u64 = hair;
    CharHair__SimulateZeroTime(call, base);
    for (const Saved& s : saved) {
        for (int w = 0; w < 4; w++) {
            REX_STORE_U32(s.point + kPoint_Pos + 4 * w, s.words[w]);
            REX_STORE_U32(s.point + kPoint_LastZ + 4 * w, s.words[4 + w]);
        }
    }
    g_stat_draws++;
}

void LogStats() {
    // every 30 s of game frames: how many hairs, and the steps they took a second
    if (g_frames - g_stat_frames_at < uint64_t(Hz() * 30)) return;
    const double seconds = double(g_frames - g_stat_frames_at) / Hz();
    if (g_stat_polls)
        REXLOG_DEBUG("console_hair_physics: {} hairs, {:.1f} polls/s, {:.1f} steps/s, {:.1f} "
                     "poses set between steps/s (all hairs together)",
                     g_hairs.size(), g_stat_polls / seconds, g_stat_steps / seconds,
                     g_stat_draws / seconds);
    g_stat_frames_at = g_frames;
    g_stat_polls = g_stat_steps = g_stat_draws = 0;
}

// Where hairs are polled, the first time each kind is (in a world or not, at
// 30 or 60 steps a second): the menus' characters (the main menu's band, the
// character creator) were found polled in their own worlds, at 30.
void NoteContext(uint32_t hair, bool in_world, double f) {
    static uint32_t seen = 0;
    const uint32_t bit = 1u << ((in_world ? 2 : 0) + (f < 45 ? 1 : 0));
    if (seen & bit) return;
    seen |= bit;
    REXLOG_INFO("console_hair_physics: hair {:08X} polled {} a world, {} steps/s", hair,
                in_world ? "in" : "outside", f);
}

void HairTail(PPCContext& ctx, uint8_t* base, uint32_t hair, bool paused) {
    if (REX_LOAD_U8(hair + kHair_Simulate) == 0) return;  // SimulateLoops and ZeroTime do nothing
    if (g_hairs.size() > kMaxObjects) g_hairs.clear();
    HairState& st = g_hairs[hair];
    const uint32_t points = CountPoints(base, hair);
    if (points != st.points) {
        st.points = points;
        st.clock = {};
        st.have_cur = false;
    }
    bool first = false;
    const uint64_t frames = st.frames.Tick(first);
    g_stat_polls++;
    LogStats();

    if (paused) {
        // held where it was drawn, as the game holds its paused hair
        if (st.have_cur) {
            DrawBetween(ctx, base, hair, st, st.alpha);
        } else {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = hair;
            CharHair__SimulateZeroTime(call, base);
        }
        return;
    }

    // the console's step: GetFPS gives 30 with the venue's post-processing
    // (world_poll.cpp, with console_hair_physics), else 60
    PPCContext fps = CallContext(ctx);
    fps.r3.u64 = hair;
    CharHair__GetFPS(fps, base);
    const double f = fps.f1.f64 > 0 ? fps.f1.f64 : 60.0;
    NoteContext(hair, band3::world_poll::FramesSincePoll() > 0, f);

    double drawn_every = 0;
    bool drawn_now = true;
    DrawnPolls(base, frames, drawn_every, drawn_now);
    const StepPlan plan = Advance(st.clock, double(frames) / Hz(), 1.0 / f, drawn_every, drawn_now);

    if (plan.steps > 0) {
        if (plan.steps > 1) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = hair;
            call.r4.u64 = uint32_t(plan.steps - 1);
            call.f1.f64 = f;
            CharHair__SimulateLoops(call, base);
        }
        if (plan.steps > 1 || !st.have_cur) {
            Snapshot(ctx, base, hair, st, st.prev);
        } else {
            st.prev.swap(st.cur);
        }
        PPCContext call = CallContext(ctx);
        call.r3.u64 = hair;
        call.r4.u64 = 1;
        call.f1.f64 = f;
        CharHair__SimulateLoops(call, base);
        Snapshot(ctx, base, hair, st, st.cur);
        if (!st.have_cur) st.prev = st.cur;
        st.have_cur = true;
        g_stat_steps += uint64_t(plan.steps);
    }
    st.alpha = plan.alpha;
    // The bones are set every poll, as the game's step sets them: the
    // character's clips pose them again before each (to their bind pose),
    // so a poll that left them would show the hair stiff. A poll that stepped
    // and draws the last step's pose has them already.
    if (st.have_cur && (plan.steps == 0 || plan.alpha < 1))
        DrawBetween(ctx, base, hair, st, plan.alpha);
}

// ---- CharSleeve ----

struct SleeveState {
    FrameClock frames;
    StepClock clock;
    Xfm prev[2], cur[2];  // the sleeve's and the top sleeve's bones, in their parents' frames
    bool have_cur = false;
    double alpha = 1;
};

std::unordered_map<uint32_t, SleeveState> g_sleeves;

// DeltaSeconds as the sleeve's step sees it while it's stepped here
thread_local double t_delta_override = -1;

void SnapshotSleeve(PPCContext& ctx, uint8_t* base, uint32_t sleeve, Xfm out[2]) {
    const uint32_t bones[2] = {REX_LOAD_U32(sleeve + kSleeve_Sleeve),
                               REX_LOAD_U32(sleeve + kSleeve_TopSleeve)};
    for (int i = 0; i < 2; i++) {
        const uint32_t parent = bones[i] ? REX_LOAD_U32(bones[i] + kTrans_Parent) : 0;
        if (!parent) continue;
        out[i] = XfmToLocal(WorldXfm(ctx, base, parent), WorldXfm(ctx, base, bones[i]));
    }
}

void DrawSleeve(PPCContext& ctx, uint8_t* base, uint32_t sleeve, SleeveState& st, double alpha) {
    const uint32_t bones[2] = {REX_LOAD_U32(sleeve + kSleeve_Sleeve),
                               REX_LOAD_U32(sleeve + kSleeve_TopSleeve)};
    for (int i = 0; i < 2; i++) {
        const uint32_t parent = bones[i] ? REX_LOAD_U32(bones[i] + kTrans_Parent) : 0;
        if (!parent) continue;
        SetWorldXfm(ctx, base, bones[i],
                    XfmFromLocal(WorldXfm(ctx, base, parent), LerpXfm(st.prev[i], st.cur[i], alpha)));
    }
}

// ---- the filters ----

struct FilterState {
    FrameClock frames;
};
std::unordered_map<uint32_t, FilterState> g_filters;

// the share of a filter's per-poll `share` for this poll of `object`
double FilterShareNow(uint8_t* base, uint32_t object, double share) {
    if (g_filters.size() > kMaxObjects) g_filters.clear();
    bool first = false;
    const uint64_t frames = g_filters[object].frames.Tick(first);
    const double rate = ConsolePollRate(band3::world_poll::FramesSincePoll() > 0, HasPost(base));
    return TimeBasedShare(share, first ? -1.0 : double(frames) / Hz(), rate);
}

bool Enabled() {
    if (REXCVAR_GET(console_hair_physics)) return true;
    // the next time it's on starts afresh
    if (!g_hairs.empty()) g_hairs.clear();
    if (!g_sleeves.empty()) g_sleeves.clear();
    if (!g_filters.empty()) g_filters.clear();
    return false;
}

}  // namespace

void CountFrame(uint8_t* base) {
    const uint32_t timeline = REX_LOAD_U32(kTheTaskMgr + kTaskMgr_Timeline);
    if (timeline && LoadF(base, timeline + kTimeline_Seconds) !=
                        LoadF(base, timeline + kTimeline_LastSeconds))
        g_frames++;
}

}  // namespace band3::char_physics

using namespace band3::char_physics;

// CharHair::Poll: the game's own up to its step (Hookup on a sync, a reset
// on a teleport, held reset at a lower LOD), then the console's steps
extern "C" void __imp__CharHair__Poll(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharHair__Poll)
{
    if (!Enabled()) {
        __imp__CharHair__Poll(ctx, base);
        return;
    }
    const uint32_t hair = ctx.r3.u32 - kHair_Pollable;
    const uint32_t me = REX_LOAD_U32(hair + kHair_Me);
    if (me) {
        if (static_cast<int32_t>(REX_LOAD_U32(me + kChar_PollState)) == 1) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = hair;
            CharHair__Hookup_823A7AD0(call, base);
        }
        if (REX_LOAD_U8(me + kChar_Teleported) != 0) REX_STORE_U32(hair + kHair_Reset, 1);
        if (static_cast<int32_t>(REX_LOAD_U32(me + kChar_MinLod)) > 0) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = hair;
            call.r4.u64 = 0;
            CharHair__DoReset(call, base);
            return;
        }
    }
    const int32_t reset = static_cast<int32_t>(REX_LOAD_U32(hair + kHair_Reset));
    if (reset > 0) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = hair;
        call.r4.u64 = uint32_t(reset);
        CharHair__DoReset(call, base);
    }
    PPCContext delta = CallContext(ctx);
    delta.r3.u64 = kTheTaskMgr;
    TaskMgr__DeltaSeconds(delta, base);
    HairTail(ctx, base, hair, float(delta.f1.f64) == 0.0f);
}

// a reset starts the hair's clock and poses afresh (the game steps once after)
extern "C" void __imp__CharHair__DoReset(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharHair__DoReset)
{
    if (!g_hairs.empty()) {
        const auto it = g_hairs.find(ctx.r3.u32);
        if (it != g_hairs.end()) {
            it->second.clock = {};
            it->second.have_cur = false;
        }
    }
    __imp__CharHair__DoReset(ctx, base);
}

extern "C" void __imp__CharHair__dt(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharHair__dt)
{
    if (!g_hairs.empty())
        for (uint32_t at : {0u, 8u}) g_hairs.erase(ctx.r3.u32 + at);
    __imp__CharHair__dt(ctx, base);
}

// CharSleeve::Poll steps once a poll with TaskMgr's DeltaSeconds as its step:
// stepped here on the console's clock with the console's step instead
extern "C" void __imp__CharSleeve__Poll(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharSleeve__Poll)
{
    const uint32_t sleeve = ctx.r3.u32;
    const uint32_t bone = REX_LOAD_U32(sleeve + kSleeve_Sleeve);
    if (!Enabled() || !bone || !REX_LOAD_U32(bone + kTrans_Parent)) {
        __imp__CharSleeve__Poll(ctx, base);
        return;
    }
    if (g_sleeves.size() > kMaxObjects) g_sleeves.clear();
    SleeveState& st = g_sleeves[sleeve];
    bool first = false;
    const uint64_t frames = st.frames.Tick(first);
    const uint32_t me = REX_LOAD_U32(sleeve + kSleeve_Me);
    if (me && REX_LOAD_U8(me + kChar_Teleported) != 0) {
        st.clock = {};
        st.have_cur = false;
    }
    PPCContext delta = CallContext(ctx);
    delta.r3.u64 = kTheTaskMgr;
    TaskMgr__DeltaSeconds(delta, base);
    if (float(delta.f1.f64) == 0.0f) {
        // paused: held where it was drawn
        if (st.have_cur) DrawSleeve(ctx, base, sleeve, st, st.alpha);
        else __imp__CharSleeve__Poll(ctx, base);
        return;
    }
    const double period = 1.0 / ConsoleStepRate(HasPost(base));
    double drawn_every = 0;
    bool drawn_now = true;
    DrawnPolls(base, frames, drawn_every, drawn_now);
    const StepPlan plan = Advance(st.clock, double(frames) / Hz(), period, drawn_every, drawn_now);
    const PPCContext entry = ctx;
    for (int i = 0; i < plan.steps; i++) {
        if (i == plan.steps - 1) {
            if (plan.steps > 1 || !st.have_cur) SnapshotSleeve(ctx, base, sleeve, st.prev);
            else std::copy(std::begin(st.cur), std::end(st.cur), std::begin(st.prev));
        }
        PPCContext call = entry;
        t_delta_override = period;
        __imp__CharSleeve__Poll(call, base);
        t_delta_override = -1;
    }
    if (plan.steps > 0) {
        SnapshotSleeve(ctx, base, sleeve, st.cur);
        if (!st.have_cur) std::copy(std::begin(st.cur), std::end(st.cur), std::begin(st.prev));
        st.have_cur = true;
    }
    st.alpha = plan.alpha;
    if (st.have_cur && (plan.steps == 0 || plan.alpha < 1))
        DrawSleeve(ctx, base, sleeve, st, plan.alpha);
}

// destructors drop their objects' clocks (Poll's this may be the object or
// a base inside it)
extern "C" void __imp__CharSleeve__dt(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharSleeve__dt)
{
    if (!g_sleeves.empty())
        for (uint32_t at : {0u, 8u, 32u}) g_sleeves.erase(ctx.r3.u32 + at);
    __imp__CharSleeve__dt(ctx, base);
}

extern "C" void __imp__CharLookAt__dt(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharLookAt__dt)
{
    if (!g_filters.empty())
        for (uint32_t at : {0u, 8u, 32u}) g_filters.erase(ctx.r3.u32 + at);
    __imp__CharLookAt__dt(ctx, base);
}

extern "C" void __imp__CharIKHead__dt(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharIKHead__dt)
{
    if (!g_filters.empty())
        for (uint32_t at : {0u, 8u, 32u}) g_filters.erase(ctx.r3.u32 + at);
    __imp__CharIKHead__dt(ctx, base);
}

extern "C" void __imp__TaskMgr__DeltaSeconds(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(TaskMgr__DeltaSeconds)
{
    if (t_delta_override >= 0) {
        ctx.f1.f64 = double(float(t_delta_override));
        return;
    }
    __imp__TaskMgr__DeltaSeconds(ctx, base);
}

// CharLookAt::Poll: its source filter blends 0.1 of the way a poll
extern "C" void __imp__CharLookAt__Poll(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharLookAt__Poll)
{
    if (!Enabled()) {
        __imp__CharLookAt__Poll(ctx, base);
        return;
    }
    const uint32_t self = ctx.r3.u32;
    t_filter_share = FilterShareNow(base, self, kLookAtShare);
    t_filter_dst = self + kLookAt_SourceFilter;
    __imp__CharLookAt__Poll(ctx, base);
    t_filter_dst = 0;
}

// CharIKHead::Poll: its head filter blends half the way a poll
extern "C" void __imp__CharIKHead__Poll(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CharIKHead__Poll)
{
    if (!Enabled()) {
        __imp__CharIKHead__Poll(ctx, base);
        return;
    }
    const uint32_t self = ctx.r3.u32;
    t_filter_share = FilterShareNow(base, self, kIKHeadShare);
    t_filter_dst = self + kIKHead_HeadFilter;
    __imp__CharIKHead__Poll(ctx, base);
    t_filter_dst = 0;
}
