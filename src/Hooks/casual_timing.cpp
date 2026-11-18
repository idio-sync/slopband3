#include "src/Hooks/casual_timing.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <bit>
#include <cstdint>
#include <vector>
#include "generated/band3_init.h"
#include "src/Hooks/casual_timing_model.h"
#include "src/settings.h"

// Casual timing: casual_timing and casual_timing_window. Rock Band 3 shrinks a
// note's timing window where the next note is close, on both sides: a note
// counts as missed half way to the next (TrackWatcherImpl::CheckForPasses), and
// an input is judged against the nearest note (GameGemList::ClosestMarkerIdx,
// from the watchers' Swing and ClosestUnplayedGem). With it on, neither side
// shrinks below the window set, and an input goes to the earliest note still
// open (src/Hooks/casual_timing_model.h has the sums). Every instrument but
// vocals goes through TrackWatcherImpl, Pro Guitar and Pro Keys included.
//
// A song played with it saves no score: at TriggerSongCompletion it's marked as
// cheating, as autoplay is, and Game's invalid-score flag (the one a skipped
// song sets) makes MetaPerformer::SaveAndUploadScores keep and upload nothing.
// Off while the band is online.
//
// rb3-xenon, src/system/beatmatch and src/band3/meta_band/MetaPerformer.cpp.
// Offsets are TU5's, checked in the recompiled code (generated/).

extern "C" void __imp__TrackWatcherImpl__CheckForPasses(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GameGemList__ClosestMarkerIdx(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BaseGuitarTrackWatcherImpl__Swing(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__DrumTrackWatcherImpl__Swing(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__RealGuitarTrackWatcherImpl__Swing(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__TrackWatcherImpl__ClosestUnplayedGem(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__KeyboardTrackWatcherImpl__ClosestUnplayedGem(PPCContext& ctx,
                                                                     uint8_t* base);
REX_EXTERN(GameGem__PlayableBy);
REX_EXTERN(TrackWatcherImpl__SendIgnore);

namespace {

namespace model = band3::casual_timing;

// globals
constexpr uint32_t kTheGamePtr = 0x82E02128;    // Game*
constexpr uint32_t kTheNetSession = 0x82CBFAF8; // NetSession*

// TrackWatcherImpl
constexpr uint32_t kWatcher_PlayerSlot = 24;     // what Playable passes to PlayableBy
constexpr uint32_t kWatcher_GemList = 28;        // GameGemList*
constexpr uint32_t kWatcher_Slop = 36;           // float mSlop
constexpr uint32_t kWatcher_IsCurrentTrack = 44; // bool
constexpr uint32_t kWatcher_SyncOffset = 60;     // float
constexpr uint32_t kWatcher_Enabled = 65;        // bool
constexpr uint32_t kWatcher_LastGemPassed = 112; // int
// TrackWatcherImpl's virtual functions, by vtable offset
constexpr uint32_t kVt_OnPass = 88;          // void OnPass(float ms, int gem)
constexpr uint32_t kVt_GemCanBePassed = 148; // bool GemCanBePassed(int gem)
constexpr uint32_t kVt_NextGemAfter = 152;   // int NextGemAfter(int gem, bool)
constexpr uint32_t kVt_Slop = 156;           // float Slop(int gem)

// GameGemList: std::vector<GameGem> at +4
constexpr uint32_t kGemList_Begin = 4;
constexpr uint32_t kGemList_End = 8;
// GameGem, 68 bytes
constexpr uint32_t kGemSize = 68;
constexpr uint32_t kGem_Ms = 0;         // float
constexpr uint32_t kGem_Slots = 0xC;    // a bit per lane or pad
constexpr uint32_t kGem_Flags = 16;     // bit 0x80: played
constexpr uint8_t kGemPlayed = 0x80;

// NetSession: mState +104 (3-6 joining or in an online game), mOnlineEnabled +108
constexpr uint32_t kNetSession_State = 104;
constexpr uint32_t kNetSession_OnlineEnabled = 108;
// Game: mInvalidScore; MetaPerformer: mCheating
constexpr uint32_t kGame_InvalidScore = 0x138;
constexpr uint32_t kMetaPerformer_Cheating = 0x350;

// at most this many notes are looked at for one input
constexpr int kMaxCandidates = 64;

bool g_used = false;      // casual timing was on at some point in this song
bool g_logged = false;    // the log said so for this song

// the watcher whose input is being judged, while a Swing or ClosestUnplayedGem
// runs, and the pad hit (drums, Pro Keys) or -1
struct Scope {
    uint32_t watcher = 0;
    int pad = -1;
};
thread_local Scope g_scope;

class ScopeGuard {
public:
    ScopeGuard(uint32_t watcher, int pad) : saved_(g_scope) { g_scope = {watcher, pad}; }
    ~ScopeGuard() { g_scope = saved_; }

private:
    Scope saved_;
};

float LoadFloat(uint8_t* base, uint32_t addr) { return std::bit_cast<float>(REX_LOAD_U32(addr)); }

// the band is online, or can be joined online (NetSession::IsLocal's tests, as
// duplicate_parts uses)
bool Online(uint8_t* base) {
    const uint32_t session = REX_LOAD_U32(kTheNetSession);
    if (!session) return false;
    const int32_t state = static_cast<int32_t>(REX_LOAD_U32(session + kNetSession_State));
    return (state >= 3 && state <= 6) || REX_LOAD_U8(session + kNetSession_OnlineEnabled) != 0;
}

bool Active(uint8_t* base) {
    return REXCVAR_GET(casual_timing) && REXCVAR_GET(casual_timing_window) > 0 && !Online(base);
}

float WindowFloor(uint8_t* base, uint32_t watcher) {
    return model::Floor(static_cast<float>(REXCVAR_GET(casual_timing_window)),
                        LoadFloat(base, watcher + kWatcher_Slop));
}

void MarkUsed() {
    g_used = true;
    if (g_logged) return;
    g_logged = true;
    REXLOG_INFO("casual timing: on for this song, smallest window {} ms; it won't save a score",
                REXCVAR_GET(casual_timing_window));
}

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x200;
    call.r13 = ctx.r13;
    return call;
}

void CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t offset) {
    const uint32_t vtable = REX_LOAD_U32(object);
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(vtable + offset));
}

bool Playable(const PPCContext& outer, uint8_t* base, uint32_t watcher, uint32_t gem) {
    PPCContext call = CallContext(outer);
    call.r3.u64 = gem;
    call.r4.u64 = REX_LOAD_U32(watcher + kWatcher_PlayerSlot);
    GameGem__PlayableBy(call, base);
    return (call.r3.u32 & 0xFF) != 0;
}

}  // namespace

namespace band3::casual_timing {

void OnSongStart() {
    g_used = false;
    g_logged = false;
}

SongEndGuard::SongEndGuard(uint8_t* base, uint32_t meta_performer) : base_(base) {
    if (!g_used) return;
    g_used = false;
    g_logged = false;
    if (meta_performer) REX_STORE_U8(meta_performer + kMetaPerformer_Cheating, 1);
    game_ = REX_LOAD_U32(kTheGamePtr);
    if (!game_) return;
    invalid_before_ = REX_LOAD_U8(game_ + kGame_InvalidScore);
    REX_STORE_U8(game_ + kGame_InvalidScore, 1);
    restore_ = true;
    REXLOG_INFO("casual timing: the song was played with it, so no score is saved");
}

SongEndGuard::~SongEndGuard() {
    uint8_t* base = base_;
    if (restore_ && REX_LOAD_U32(kTheGamePtr) == game_)
        REX_STORE_U8(game_ + kGame_InvalidScore, invalid_before_);
}

}  // namespace band3::casual_timing

// void TrackWatcherImpl::CheckForPasses(float ms): the retail loop, with a
// note's pass time from model::PassTime
extern "C" REX_FUNC(TrackWatcherImpl__CheckForPasses)
{
    const uint32_t watcher = ctx.r3.u32;
    if (!Active(base)) return __imp__TrackWatcherImpl__CheckForPasses(ctx, base);
    MarkUsed();

    const float ms = static_cast<float>(ctx.f1.f64);
    const uint32_t list = REX_LOAD_U32(watcher + kWatcher_GemList);
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const int32_t count =
        static_cast<int32_t>((REX_LOAD_U32(list + kGemList_End) - begin) / kGemSize);
    const int32_t last = count - 1;
    const float floor = WindowFloor(base, watcher);
    const float sync = LoadFloat(base, watcher + kWatcher_SyncOffset);
    auto gem_at = [&](int32_t i) { return begin + static_cast<uint32_t>(i) * kGemSize; };

    while (static_cast<int32_t>(REX_LOAD_U32(watcher + kWatcher_LastGemPassed)) != last) {
        const int32_t i = static_cast<int32_t>(REX_LOAD_U32(watcher + kWatcher_LastGemPassed)) + 1;

        PPCContext call = CallContext(ctx);
        call.r3.u64 = watcher;
        call.r4.u64 = static_cast<uint32_t>(i);
        CallVirtual(call, base, watcher, kVt_GemCanBePassed);
        if (!(call.r3.u32 & 0xFF)) break;

        const float t = LoadFloat(base, gem_at(i) + kGem_Ms);
        call = CallContext(ctx);
        call.r3.u64 = watcher;
        call.r4.u64 = static_cast<uint32_t>(i);
        CallVirtual(call, base, watcher, kVt_Slop);
        const float slop_i = static_cast<float>(call.f1.f64);

        call = CallContext(ctx);
        call.r3.u64 = watcher;
        call.r4.u64 = static_cast<uint32_t>(i);
        call.r5.u64 = 0;
        CallVirtual(call, base, watcher, kVt_NextGemAfter);
        const int32_t next = call.r3.s32;
        const bool has_next = next != -1;
        const float t_next = has_next ? LoadFloat(base, gem_at(next) + kGem_Ms) : 0.0f;

        float pass = model::PassTime(t, slop_i, has_next, t_next, sync, floor);
        if (!Playable(ctx, base, watcher, gem_at(i))) pass = t;
        if (!(pass < ms)) break;

        REX_STORE_U32(watcher + kWatcher_LastGemPassed, static_cast<uint32_t>(i));
        if (REX_LOAD_U8(gem_at(i) + kGem_Flags) & kGemPlayed) continue;
        const bool playable = Playable(ctx, base, watcher, gem_at(i));
        const bool enabled = REX_LOAD_U8(watcher + kWatcher_Enabled) != 0;
        if (!playable && !REX_LOAD_U8(watcher + kWatcher_IsCurrentTrack)) continue;
        call = CallContext(ctx);
        call.r3.u64 = watcher;
        call.f1.f64 = ms;
        call.r5.u64 = static_cast<uint32_t>(i);
        if (playable && enabled)
            CallVirtual(call, base, watcher, kVt_OnPass);
        else
            TrackWatcherImpl__SendIgnore(call, base);
    }
}

// int GameGemList::ClosestMarkerIdx(float ms): while a watcher judges an
// input, the earliest note still open (model::Pick) where model::Choose takes
// it; else the nearest note as the game picks it
extern "C" REX_FUNC(GameGemList__ClosestMarkerIdx)
{
    const Scope scope = g_scope;
    const uint32_t list = ctx.r3.u32;
    if (!scope.watcher || REX_LOAD_U32(scope.watcher + kWatcher_GemList) != list ||
        !Active(base))
        return __imp__GameGemList__ClosestMarkerIdx(ctx, base);

    const float q = static_cast<float>(ctx.f1.f64);
    const uint32_t watcher = scope.watcher;
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const int32_t count =
        static_cast<int32_t>((REX_LOAD_U32(list + kGemList_End) - begin) / kGemSize);
    const float slop = LoadFloat(base, watcher + kWatcher_Slop);
    const int32_t first =
        std::max(static_cast<int32_t>(REX_LOAD_U32(watcher + kWatcher_LastGemPassed)) + 1, 0);

    // the notes from the first unpassed one to the first out of reach, which
    // Pick needs for the gap after the last in reach
    std::vector<model::Gem> gems;
    gems.reserve(16);
    for (int32_t i = first; i < count && static_cast<int>(gems.size()) < kMaxCandidates; i++) {
        const uint32_t gem = begin + static_cast<uint32_t>(i) * kGemSize;
        model::Gem g;
        g.ms = LoadFloat(base, gem + kGem_Ms);
        g.played = (REX_LOAD_U8(gem + kGem_Flags) & kGemPlayed) != 0;
        g.slots = REX_LOAD_U32(gem + kGem_Slots);
        const bool beyond = g.ms - q > slop;
        g.playable = !beyond && !g.played && Playable(ctx, base, watcher, gem);
        gems.push_back(g);
        if (beyond) break;
    }
    const int picked = model::Pick(gems.data(), static_cast<int>(gems.size()), 0, q, slop,
                                   WindowFloor(base, watcher), scope.pad);
    __imp__GameGemList__ClosestMarkerIdx(ctx, base);
    const int nearest = ctx.r3.s32;
    ctx.r3.u64 = static_cast<uint32_t>(
        model::Choose(nearest, picked < 0 ? -1 : first + picked, scope.pad));
}

// The inputs: each judged with ClosestMarkerIdx inside.

// bool BaseGuitarTrackWatcherImpl::Swing(int slot, bool, bool, GemHitFlags):
// guitar, bass and five-lane keys; a strum is judged on its chord
extern "C" REX_FUNC(BaseGuitarTrackWatcherImpl__Swing)
{
    ScopeGuard scope(ctx.r3.u32, -1);
    __imp__BaseGuitarTrackWatcherImpl__Swing(ctx, base);
}

// bool DrumTrackWatcherImpl::Swing(int slot, bool, bool, GemHitFlags): the pad hit
extern "C" REX_FUNC(DrumTrackWatcherImpl__Swing)
{
    const int32_t slot = ctx.r4.s32;
    ScopeGuard scope(ctx.r3.u32, slot >= 0 && slot < 32 ? slot : -1);
    __imp__DrumTrackWatcherImpl__Swing(ctx, base);
}

// RealGuitarTrackWatcherImpl::Swing: Pro Guitar, judged on its chord
extern "C" REX_FUNC(RealGuitarTrackWatcherImpl__Swing)
{
    ScopeGuard scope(ctx.r3.u32, -1);
    __imp__RealGuitarTrackWatcherImpl__Swing(ctx, base);
}

// int TrackWatcherImpl::ClosestUnplayedGem(float ms, int slot): hammer-ons and
// pull-offs, and fret presses; on a chord
extern "C" REX_FUNC(TrackWatcherImpl__ClosestUnplayedGem)
{
    ScopeGuard scope(ctx.r3.u32, -1);
    __imp__TrackWatcherImpl__ClosestUnplayedGem(ctx, base);
}

// int KeyboardTrackWatcherImpl::ClosestUnplayedGem(float ms, int slot): Pro
// Keys, a key at a time (the float takes r4's place, so the key is in r5)
extern "C" REX_FUNC(KeyboardTrackWatcherImpl__ClosestUnplayedGem)
{
    const int32_t slot = ctx.r5.s32;
    ScopeGuard scope(ctx.r3.u32, slot >= 0 && slot < 32 ? slot : -1);
    __imp__KeyboardTrackWatcherImpl__ClosestUnplayedGem(ctx, base);
}
