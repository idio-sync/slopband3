#include "auto_singer.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <atomic>
#include <chrono>
#include "generated/band3_init.h"
#include "src/Game/Script.h"
#include "src/Party/party_queue.h"
#include "src/Test/game_state.h"

// GameConfig::AssignTracks adds the singer to a song's tracks when the modifier
// is on, the song has vocals and no player sings, always on Medium. Offsets are
// TU5's, from rb3-xenon (game/BandUser.h).

REX_EXTERN(BandUserMgr__GetUserFromSlot);
extern "C" void __imp__GameConfig__AssignTracks(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PlayerTrackConfigList__SetAutoVocals(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PlayerTrackConfigList__SetUseVocalHarmony(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandUser__SetDifficulty_8268BA18(PPCContext& ctx, uint8_t* base);

namespace band3::auto_singer {

namespace {

constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
constexpr uint32_t kSlots = 4;
constexpr uint32_t kBandUser_TrackType = 16;
constexpr uint32_t kBandUser_ControllerType = 20;
constexpr uint32_t kBandUser_OvershellState = 32;
constexpr uint32_t kTrackVocals = 3;
constexpr uint32_t kControllerMic = 2;
constexpr uint32_t kState_ChoosePart = 10;

constexpr int kNoSignUp = -2;
std::atomic<int> g_sign_up{kNoSignUp};

// game thread
int g_difficulty = party_queue::kNoDifficulty;
bool g_assigning = false, g_added = false, g_harmonies = false;  // in AssignTracks

// the band has players, and none is there to sing
bool NobodySings(const PPCContext& ctx, uint8_t* base) {
    const uint32_t mgr = REX_LOAD_U32(kTheBandUserMgr);
    if (!mgr) return false;
    bool anyone = false;
    for (uint32_t slot = 0; slot < kSlots; slot++) {
        PPCContext call{};
        call.r1.u64 = ctx.r1.u32 - 0x400;
        call.r13 = ctx.r13;
        call.r3.u64 = mgr;
        call.r4.u64 = slot;
        BandUserMgr__GetUserFromSlot(call, base);
        const uint32_t user = call.r3.u32;
        if (!user) continue;
        anyone = true;
        if (REX_LOAD_U32(user + kBandUser_ControllerType) == kControllerMic) return false;
        // it's the last song's while they choose
        if (REX_LOAD_U32(user + kBandUser_TrackType) == kTrackVocals &&
            REX_LOAD_U32(user + kBandUser_OvershellState) != kState_ChoosePart) {
            return false;
        }
    }
    return anyone;
}

}  // namespace

void SetSignUp(std::optional<int> difficulty) { g_sign_up = difficulty.value_or(kNoSignUp); }

void RunFrame(PPCContext& ctx, uint8_t* base) {
    using Clock = std::chrono::steady_clock;
    constexpr auto kEvery = std::chrono::milliseconds(250);
    constexpr auto kKeepFor = std::chrono::seconds(10);
    static Clock::time_point checked{}, wanted_at{};
    static bool wanted = false;
    const auto now = Clock::now();
    if (now - checked < kEvery || test::GameState::Get().InGame()) return;
    checked = now;

    const int sign_up = g_sign_up;
    g_difficulty = sign_up == kNoSignUp ? party_queue::kNoDifficulty : sign_up;
    const bool want = sign_up != kNoSignUp && NobodySings(ctx, base);
    if (want) wanted_at = now;
    // only as it changes, so that the mode's own switch in the menus still works
    if (want == wanted || (!want && now - wanted_at < kKeepFor)) return;
    wanted = want;
    // $band3_added_singer: the mode was off before
    RunScriptInMainDir(ctx, base, want
        ? "{if {&& {session_mgr is_local} {! {modifier_mgr is_modifier_active mod_auto_vocals}}}"
          " {overshell enable_auto_vocals} {set $band3_added_singer TRUE}}"
        : "{do {if {&& $band3_added_singer {modifier_mgr is_modifier_active mod_auto_vocals}}"
          " {modifier_mgr toggle_modifier_enabled mod_auto_vocals} {overshell update_all}}"
          " {set $band3_added_singer FALSE}}");
    REXLOG_INFO("Vocals: {}", want ? "a singer without a controller joins the band" : "the singer without a controller leaves");
}

}  // namespace band3::auto_singer

extern "C" REX_FUNC(GameConfig__AssignTracks) {
    using namespace band3::auto_singer;
    using band3::test::AutoSinger;
    g_added = g_harmonies = false;
    g_assigning = true;
    __imp__GameConfig__AssignTracks(ctx, base);
    g_assigning = false;
    band3::test::GameState::Get().SetAutoSinger(!g_added      ? AutoSinger::kNone
                                                : g_harmonies ? AutoSinger::kHarmonies
                                                              : AutoSinger::kLead);
}

// PlayerTrackConfigList::SetAutoVocals(bool): only called with no player singing
extern "C" REX_FUNC(PlayerTrackConfigList__SetAutoVocals) {
    band3::auto_singer::g_added = (ctx.r4.u32 & 0xFF) != 0;
    __imp__PlayerTrackConfigList__SetAutoVocals(ctx, base);
}

extern "C" REX_FUNC(PlayerTrackConfigList__SetUseVocalHarmony) {
    band3::auto_singer::g_harmonies = (ctx.r4.u32 & 0xFF) != 0;
    __imp__PlayerTrackConfigList__SetUseVocalHarmony(ctx, base);
}

// BandUser::SetDifficulty(Difficulty): once the singer is in, the next is theirs
extern "C" REX_FUNC(BandUser__SetDifficulty_8268BA18) {
    using namespace band3::auto_singer;
    if (g_assigning && g_added) {
        g_assigning = false;
        if (g_difficulty != band3::party_queue::kNoDifficulty) ctx.r4.u64 = static_cast<uint32_t>(g_difficulty);
        REXLOG_INFO("Vocals: the singer without a controller is on difficulty {}", ctx.r4.u32);
    }
    __imp__BandUser__SetDifficulty_8268BA18(ctx, base);
}
