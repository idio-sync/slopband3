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

#include <rex/hook.h>
#include <rex/logging.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/settings.h"

extern "C" void __imp__BandCharacter__ComputeScreenSize(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(BandCharacter__ComputeScreenSize)
{
    __imp__BandCharacter__ComputeScreenSize(ctx, base);
    // each Lod's mScreenSize is at most 10000 (Character.h)
    constexpr double kLargerThanAnyLod = 1.0e9;
    if (REXCVAR_GET(force_band_detail) && ctx.f1.f64 > 0) ctx.f1.f64 = kLargerThanAnyLod;
}
