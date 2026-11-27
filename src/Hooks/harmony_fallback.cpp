#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Game/Symbol.h"
#include "src/Game/guest_layout.h"
#include "src/Hooks/harmony_fallback.h"

// Harmonies fall back to lead vocals.
//
// OvershellSlot::SelectPartImpl(TrackType, bool harmony, bool pro_drums) checks
// a part against the song or setlist (MetaPerformer) before taking it. For a
// harmony pick it asks two more things:
//   - SetlistHasVocalHarmony: no song has harmonies -> kState_ChoosePartDenial,
//     "This part is not available for the selected song." The singer has to back
//     out and pick Vocals, which then becomes their slot's default
//     ($default_slotN), so the next song with harmonies starts on Vocals too.
//   - SetHasMissingVocalHarmony: some song hasn't -> kState_ChoosePartWarn, "At
//     least one of the songs in the setlist is missing this part. Are you sure?"
//     Saying yes plays harmonies where a song has them and lead vocals where it
//     hasn't.
// Here neither stops the pick: with no harmonies anywhere the pick becomes lead
// vocals (the script has already saved Harmony as the slot's default, so the
// next song with harmonies gets them), and a setlist with some gets harmonies
// without the warning, as its yes would. A set with no vocals at all, and
// practice (a single song, where the script tells the practice panel it's a
// harmony part after the pick), keep the game's checks.

REX_EXTERN(MetaPerformer__Current);
REX_EXTERN(MetaPerformer__PartPlaysInSet);
REX_EXTERN(MetaPerformer__SetlistHasVocalHarmony);
REX_EXTERN(GameMode__InMode);
extern "C" void __imp__MetaPerformer__SetHasMissingVocalHarmony(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kTheGameMode = 0x82E02530;  // GameMode*

// a harmony pick is being taken (game thread)
thread_local int g_picking = 0;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x400;
    call.r13 = ctx.r13;
    return call;
}

bool InMode(const PPCContext& ctx, uint8_t* base, const char* name) {
    const uint32_t mode = REX_LOAD_U32(kTheGameMode);
    if (!mode) return false;
    PPCContext call = CallContext(ctx);
    const uint32_t sym = band3::Symbol(call, base, name).value(base);
    if (!sym) return false;
    call = CallContext(ctx);
    call.r3.u64 = mode;
    call.r4.u64 = sym;
    GameMode__InMode(call, base);
    return call.r3.u32 & 0xFF;
}

}  // namespace

band3::harmony_fallback::PickScope::PickScope(PPCContext& ctx, uint8_t* base) {
    if (ctx.r4.u32 != band3::guest::kTrackVocals || !(ctx.r5.u32 & 0xFF)) return;
    PPCContext call = CallContext(ctx);
    MetaPerformer__Current(call, base);
    const uint32_t performer = call.r3.u32;
    if (!performer || InMode(ctx, base, "practice")) return;

    call = CallContext(ctx);
    const uint32_t vocals = band3::Symbol(call, base, "vocals").value(base);
    if (!vocals) return;
    call = CallContext(ctx);
    call.r3.u64 = performer;
    call.r4.u64 = vocals;
    MetaPerformer__PartPlaysInSet(call, base);
    if (!(call.r3.u32 & 0xFF)) return;  // no vocals at all: the game's denial

    call = CallContext(ctx);
    call.r3.u64 = performer;
    MetaPerformer__SetlistHasVocalHarmony(call, base);
    if (call.r3.u32 & 0xFF) {
        active_ = true;
        g_picking++;
        REXLOG_INFO("harmony_fallback: harmonies picked; songs without them play lead vocals");
    } else {
        ctx.r5.u64 = 0;
        REXLOG_INFO("harmony_fallback: harmonies picked, none in the song: lead vocals");
    }
}

band3::harmony_fallback::PickScope::~PickScope() {
    if (active_) g_picking--;
}

// MetaPerformer::SetHasMissingVocalHarmony: some song in the set has no
// harmonies. Only SelectPartImpl asks; while a harmony pick is taken there,
// that's no reason to stop it.
extern "C" REX_FUNC(MetaPerformer__SetHasMissingVocalHarmony) {
    if (g_picking > 0) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__MetaPerformer__SetHasMissingVocalHarmony(ctx, base);
}
