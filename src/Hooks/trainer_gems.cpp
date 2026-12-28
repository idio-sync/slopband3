#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/types.h>
#include <cstdint>
#include "src/sdk_compat/kernel.h"

// The instrument trainers' notes, cleared before the list they point into is
// replaced.
//
// GemTrainerPanel::CopyGems writes a lesson's next notes: GameGemList::SetGems
// refills the player's note list, then GemManager::ClearAllGems takes the old
// notes off the track. Each Gem on the track points at its note in that list,
// whose storage SetGems frees when the new notes need more room, so
// Gem::RemoveAllInstances looks for the old notes' widgets by times read from
// freed memory (or from the new notes, when the storage is reused). The track's
// widgets are all cleared just after, which hides it. rb3-xenon found it with
// AddressSanitizer and clears first in its native port; so does this. Nothing
// between the two calls reads the track, so only their order changes.

extern "C" void __imp__GemTrainerPanel__CopyGems_826ABBB8(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GameGemList__SetGems(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemManager__ClearAllGems(PPCContext& ctx, uint8_t* base);

namespace {
// GemTrainerPanel: its GemManager* (null without a track: CopyGems then does nothing)
constexpr uint32_t kPanelGemManager = 132;

// CopyGems is running: its GemManager, still to be cleared
thread_local uint32_t t_to_clear = 0;
// and once cleared, the same one, whose clear after SetGems is skipped
thread_local uint32_t t_cleared = 0;
}  // namespace

// GemTrainerPanel::CopyGems(int tick)
extern "C" REX_FUNC(GemTrainerPanel__CopyGems_826ABBB8) {
    const uint32_t panel = ctx.r3.u32;
    t_to_clear = *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, panel + kPanelGemManager);
    t_cleared = 0;
    __imp__GemTrainerPanel__CopyGems_826ABBB8(ctx, base);
    t_to_clear = 0;
    t_cleared = 0;
}

// GameGemList::SetGems(...), called by CopyGems alone
extern "C" REX_FUNC(GameGemList__SetGems) {
    if (const uint32_t manager = t_to_clear) {
        PPCContext call{};
        call.r1.u64 = ctx.r1.u32 - 0x100;
        call.r13 = ctx.r13;
        call.r3.u64 = manager;
        __imp__GemManager__ClearAllGems(call, base);
        t_to_clear = 0;
        t_cleared = manager;
        REXLOG_DEBUG("Trainer: cleared the track's notes before replacing their list");
    }
    __imp__GameGemList__SetGems(ctx, base);
}

// GemManager::ClearAllGems()
extern "C" REX_FUNC(GemManager__ClearAllGems) {
    if (t_cleared && t_cleared == ctx.r3.u32) {
        t_cleared = 0;
        return;
    }
    __imp__GemManager__ClearAllGems(ctx, base);
}
