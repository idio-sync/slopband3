// The level of detail the game drops to, kept (rb3-xenon char/Character.cpp,
// world/Crowd.cpp, world/Reflection.cpp).
//
// force_band_detail: Character::DrawShowing picks a character's LOD each frame
// from ComputeScreenSize (each Lod's screen size the threshold for the next,
// +-9% hysteresis), unless its mForceLod is set; and draws its self-shadow only
// at LOD 0 or 1. A band member's (BandCharacter::ComputeScreenSize, its
// outfit's) reads as larger than any threshold, so it's always LOD 0. A shot's
// forced LOD is cleared in BandCamShot::StartAnim's hook (graphics.cpp).
// Nothing else reads it (CharacterTest's debug text aside); the crowd are
// plain Characters and keep theirs.
//
// force_crowd_detail: WorldCrowd::DrawShowing draws each kind of crowd member
// into a picture, then the crowd's cards from it (SetMatAndCameraLod); the
// crowd's lod (a venue's, 0 to 2) picks which of three: 256x512, 128x256 or
// 64x128, made once for every crowd. While it draws, its lod reads 0.
//
// force_reflection_detail: WorldReflection::DrawShowing (shiny floors) sets
// the characters on its lod_chars list to LOD 1 (DoLOD(1), inlined:
// Character::SetLodType), draws the reflection, then sets them back to -1.
// While a reflection draws, Character::DrawLod's LOD 1 for a character held
// there is 0 when the character last drew at 0 (its mLastLod: the camera's own
// view's, DrawLodOrShadow's store of the reflection's undone after), so a
// member drawn at full detail is reflected at full detail; one drawn at 1 or 2
// keeps the game's 1.

#include <rex/hook.h>
#include <rex/logging.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Hooks/detail.h"
#include "src/settings.h"

namespace {

// Character: the LOD it last drew at, and its forced one (-1 none)
constexpr uint32_t kChar_LastLod = 0x1EC;
constexpr uint32_t kChar_ForceLod = 0x1F0;

// WorldReflection::DrawShowing's on this thread
thread_local int t_reflecting = 0;

}  // namespace

extern "C" void __imp__BandCharacter__ComputeScreenSize(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(BandCharacter__ComputeScreenSize)
{
    __imp__BandCharacter__ComputeScreenSize(ctx, base);
    // each Lod's mScreenSize is at most 10000 (Character.h)
    constexpr double kLargerThanAnyLod = 1.0e9;
    if (REXCVAR_GET(force_band_detail) && ctx.f1.f64 > 0) ctx.f1.f64 = kLargerThanAnyLod;
}

namespace band3::detail {

namespace {
// WorldCrowd (RndDrawable first, at 0): its mLod
constexpr uint32_t kCrowd_Lod = 0x68;
}  // namespace

int32_t BeginCrowdDraw(uint8_t* base, uint32_t crowd) {
    if (!REXCVAR_GET(force_crowd_detail) || !crowd) return -1;
    const int32_t had = static_cast<int32_t>(REX_LOAD_U32(crowd + kCrowd_Lod));
    if (had <= 0) return -1;
    REX_STORE_U32(crowd + kCrowd_Lod, 0);
    return had;
}

void EndCrowdDraw(uint8_t* base, uint32_t crowd, int32_t had) {
    if (had > 0) REX_STORE_U32(crowd + kCrowd_Lod, uint32_t(had));
}

}  // namespace band3::detail

extern "C" void __imp__WorldReflection__DrawShowing(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(WorldReflection__DrawShowing)
{
    t_reflecting++;
    __imp__WorldReflection__DrawShowing(ctx, base);
    t_reflecting--;
}

// Character::DrawLod(this, int lod), a Character's own `this`
extern "C" void __imp__Character__DrawLod(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(Character__DrawLod)
{
    const uint32_t me = ctx.r3.u32;
    if (t_reflecting == 0 || ctx.r4.s32 != 1 || !REXCVAR_GET(force_reflection_detail) ||
        static_cast<int32_t>(REX_LOAD_U32(me + kChar_ForceLod)) != 1) {
        __imp__Character__DrawLod(ctx, base);
        return;
    }
    const uint32_t last = REX_LOAD_U32(me + kChar_LastLod);
    if (last == 0) ctx.r4.u64 = 0;
    __imp__Character__DrawLod(ctx, base);
    REX_STORE_U32(me + kChar_LastLod, last);
}
