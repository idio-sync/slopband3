#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <atomic>
#include <bit>
#include <cstdint>
#include <utility>
#include <vector>
#include "generated/band3_init.h"
#include "src/Input/joypad_lag_status.h"
#include "src/settings.h"

// The extra lag RB3 builds in per controller type (see
// Input/joypad_lag_status.h). ProfileMgr's constructor asks
// GetJoypadExtraLagInits for every JoypadType and LagContext once and keeps the
// answers; this hands back joypad_lag's number where it sets one, and notes
// both for the Instrument Lab.
//
// Scripts can change the table afterwards with {profile_mgr
// set_joypad_extra_lag type context ms}: Rock Band 3 Deluxe's Controller Input
// Offsets do, from its menu and again at every start for each offset it has
// saved (_ark/dx/read_write/dx_reader_macros.dta, as of r1772). joypad_lag
// wins: after ProfileMgr handles any message, the numbers it sets go back in,
// so Deluxe's menu shows them and can't move them. Types and contexts it
// doesn't set stay Deluxe's to change.

extern "C" void __imp__ProfileMgr__GetJoypadExtraLagInits(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ProfileMgr__Handle_82549128(PPCContext& ctx, uint8_t* base);

namespace {

using namespace band3::input;

// ProfileMgr's table, as GetPadExtraLag reads it: a float[LagContext] per
// JoypadType, through a pointer each
constexpr uint32_t kProfileMgr_JoypadExtraLag = 0x2C;

// the ProfileMgr whose constructor asked for the table, the game's one
std::atomic<uint32_t> g_profile_mgr{0};

// joypad_lag, read the first time the game asks, which is at startup
const JoypadLagOverrides& Overrides() {
    static const JoypadLagOverrides overrides = [] {
        JoypadLagOverrides o{};
        for (const auto& bad : ParseJoypadLagOverrides(REXCVAR_GET(joypad_lag), o)) {
            REXLOG_WARN("joypad_lag: can't read '{}' (type=ms or type=ms/video/audio)", bad);
        }
        return o;
    }();
    return overrides;
}

// Puts joypad_lag's numbers back in ProfileMgr's table where a script moved them.
void KeepOverrides(uint8_t* base) {
    const uint32_t profile_mgr = g_profile_mgr.load(std::memory_order_relaxed);
    if (!profile_mgr) return;
    const uint32_t rows = REX_LOAD_U32(profile_mgr + kProfileMgr_JoypadExtraLag);
    if (!rows) return;
    for (uint32_t type = 0; type < kLagJoypadTypes; type++) {
        if (!Overrides()[type]) continue;
        const uint32_t row = REX_LOAD_U32(rows + type * 4);
        if (!row) continue;
        for (uint32_t context = 0; context < kLagContexts; context++) {
            const uint32_t at = row + context * 4;
            const float now = std::bit_cast<float>(REX_LOAD_U32(at));
            const float want = ApplyJoypadLagOverride(Overrides(), type, context, now);
            if (want == now) continue;
            REX_STORE_U32(at, std::bit_cast<uint32_t>(want));
            REXLOG_INFO("joypad_lag: kept type {} {} lag at {} ms (a script set {} ms)", type,
                        LagContextName(static_cast<int>(context)), want, now);
        }
    }
}

}

std::vector<std::pair<uint32_t, float>> band3::input::ScriptMovedGameLags(uint8_t* base) {
    std::vector<std::pair<uint32_t, float>> out;
    const uint32_t profile_mgr = g_profile_mgr.load(std::memory_order_relaxed);
    if (!profile_mgr) return out;
    const uint32_t rows = REX_LOAD_U32(profile_mgr + kProfileMgr_JoypadExtraLag);
    if (!rows) return out;
    for (uint32_t type = 0; type < kLagJoypadTypes; type++) {
        const auto built = JoypadLagFor(type);
        const uint32_t row = REX_LOAD_U32(rows + type * 4);
        if (!built || !row) continue;
        const float now = std::bit_cast<float>(REX_LOAD_U32(row + kLagGame * 4));
        if (now != built->used[kLagGame]) out.emplace_back(type, now);
    }
    return out;
}

// float ProfileMgr::GetJoypadExtraLagInits(this, JoypadType, LagContext) const
extern "C" REX_FUNC(ProfileMgr__GetJoypadExtraLagInits)
{
    g_profile_mgr.store(ctx.r3.u32, std::memory_order_relaxed);
    const uint32_t type = ctx.r4.u32;
    const uint32_t context = ctx.r5.u32;
    __imp__ProfileMgr__GetJoypadExtraLagInits(ctx, base);

    const float game_ms = static_cast<float>(ctx.f1.f64);
    const float used_ms = ApplyJoypadLagOverride(Overrides(), type, context, game_ms);
    if (used_ms != game_ms) {
        REXLOG_INFO("joypad_lag: type {} {} lag {} ms (the game's is {} ms)", type,
                    LagContextName(static_cast<int>(context)), used_ms, game_ms);
        ctx.f1.f64 = used_ms;
    }
    RecordJoypadLag(type, context, game_ms, used_ms);
}

// DataNode ProfileMgr::Handle(DataArray*, bool): set_joypad_extra_lag among
// the rest, so joypad_lag goes back over whatever it set
extern "C" REX_FUNC(ProfileMgr__Handle_82549128)
{
    __imp__ProfileMgr__Handle_82549128(ctx, base);
    KeepOverrides(base);
}
