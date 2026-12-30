#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"

// Customize Character for a guest (a player with no profile) on one of the
// game's own characters.
//
// ClosetMgr::UpdateCurrentCharacter keeps the profile the customize screens
// work with: a made character's is its owner's, whoever picked it, and one of
// the game's gets the player's, which a guest hasn't got. Nothing there checks
// for that: CustomizePanel::Load asks it for the face paint key, the clothes
// lists for what's been earned and what's new, a change marks it as needing a
// save, and the art maker lists its art, so the first of them crashed. Rock
// Band 3 never got that far, as its main menu only opens Customize on a
// character that can be saved (is_char_customizable); Deluxe's opens it on any.
//
// ProfileMgr has a BandProfile for each controller, signed in or not, so a
// guest gets their controller's own: an empty one, with nothing earned. It's
// never saved (ProfileMgr::GetShouldAutosaveProfiles wants the controller
// signed in and its save loaded), and no other player's profile is touched.

extern "C" void __imp__ClosetMgr__UpdateCurrentCharacter(PPCContext& ctx, uint8_t* base);
REX_EXTERN(ProfileMgr__GetProfileFromPad);

namespace {

constexpr uint32_t kTheProfileMgr = 0x82DFD818;  // ProfileMgr object
// ClosetMgr
constexpr uint32_t kClosetMgr_User = 24;     // LocalBandUser*
constexpr uint32_t kClosetMgr_Profile = 36;  // BandProfile*
// LocalBandUser's vbtable: where its LocalUser is, as UpdateCurrentCharacter
// finds it for ProfileMgr::GetProfileForUser
constexpr uint32_t kVbtable_LocalUser = 12;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x200;
    call.r13 = ctx.r13;
    return call;
}

// LocalUser::GetPadNum(), the first of its virtual functions
uint32_t PadOf(PPCContext& call, uint8_t* base, uint32_t band_user) {
    const uint32_t vbase = band_user + 4;
    const uint32_t local_user = vbase + REX_LOAD_U32(REX_LOAD_U32(vbase) + kVbtable_LocalUser);
    PPCContext& ctx = call;  // the name REX_CALL_INDIRECT_FUNC uses
    ctx.r3.u64 = local_user;
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(local_user)));
    return ctx.r3.u32;
}

}  // namespace

// ClosetMgr::UpdateCurrentCharacter(ClosetMgr*)
extern "C" REX_FUNC(ClosetMgr__UpdateCurrentCharacter) {
    const PPCContext before = ctx;
    const uint32_t closet = ctx.r3.u32;
    __imp__ClosetMgr__UpdateCurrentCharacter(ctx, base);
    const uint32_t user = REX_LOAD_U32(closet + kClosetMgr_User);
    if (REX_LOAD_U32(closet + kClosetMgr_Profile) || !user) return;

    PPCContext call = CallContext(before);
    const uint32_t pad = PadOf(call, base, user);
    call = CallContext(before);
    call.r3.u64 = kTheProfileMgr;
    call.r4.u64 = pad;
    ProfileMgr__GetProfileFromPad(call, base);
    REX_STORE_U32(closet + kClosetMgr_Profile, call.r3.u32);
    REXLOG_INFO("Customize Character: player {} is a guest, so the changes aren't kept", pad + 1);
}
