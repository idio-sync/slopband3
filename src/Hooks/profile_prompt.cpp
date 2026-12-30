#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Content/profiles.h"
#include "src/Party/party_band.h"
#include "src/settings.h"

// The skip_profile_prompt setting. When a player presses Start to join outside
// a song's setup, OvershellSlot::OnMsg(AddLocalUserResultMsg) puts their slot on
// kState_ChooseProfile: No Profile, Sign In (band3 calls it Choose Profile), Swap to User. Each update,
// OvershellPanel::ResolveChooseProfileStates answers it for a signed-in player
// with LeaveOptions, the call No Profile makes (ui/overshell/slot_states.dta,
// overshell_continue_without_profile), so only players who aren't signed in see
// it. With the setting on, the join answers it for them the same way, so they
// join as guests at once, but only while there's no profile left to sign in
// with (src/Content/profiles.h): with one free, the prompt stays, as on a
// console, and Sign In opens band3's sign-in screen (profile_xam.cpp).
// rb3-xenon, src/band3/meta_band/OvershellSlot.cpp and OvershellPanel.cpp.

extern "C" void __imp__OvershellSlot__OnMsg_825E17A8(PPCContext& ctx, uint8_t* base);
REX_EXTERN(OvershellSlot__GetUser);
REX_EXTERN(OvershellSlot__LeaveOptions);

namespace {

// OvershellSlotStateID
constexpr uint32_t kState_ChooseProfile = 31;
// BandUser::mOvershellState, which BandUser::SetOvershellSlotState writes
constexpr uint32_t kBandUser_OvershellState = 32;

// a stack below the hooked function's frame, with the caller's r13
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

}

// DataNode OvershellSlot::OnMsg(this, const AddLocalUserResultMsg&): r3 is the
// DataNode it returns, r4 this
extern "C" REX_FUNC(OvershellSlot__OnMsg_825E17A8)
{
    const uint32_t slot = ctx.r4.u32;
    PPCContext call = CallContext(ctx);
    __imp__OvershellSlot__OnMsg_825E17A8(ctx, base);
    // at a party with the menus locked, always as a guest, but on the queue
    // screen, where there's time and the panels work
    const bool party = band3::party_queue::Locked() && !band3::party_queue::QueueScreenUp();
    if (!party && (!REXCVAR_GET(skip_profile_prompt) || band3::profiles::Live().AnyFree())) return;

    call.r3.u64 = slot;
    OvershellSlot__GetUser(call, base);
    const uint32_t user = call.r3.u32;
    if (!user || REX_LOAD_U32(user + kBandUser_OvershellState) != kState_ChooseProfile) return;

    REXLOG_INFO("skip_profile_prompt: a player joined; answering Choose Profile with No Profile ({})",
                party ? "the party queue has the menus locked" : "every profile is signed in");
    call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__LeaveOptions(call, base);
}
