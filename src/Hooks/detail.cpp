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
//
// force_3d_crowd (experimental): each shot picks which crowd members are 3D
// characters (CamShot::StartAnim: each CamShotCrowd's list to the crowd's
// Set3DCharList); the rest are flat cards. A crowd's force_3D_crowd (a venue
// can set it) makes every member showing 3D (Force3DCrowd(true):
// Set3DCharAll, and Set3DCharList then does nothing). With the setting on, a
// shot's Set3DCharList turns that on first; off again, the crowds it was
// turned on for are turned back (Force3DCrowd(false) resets the fullness to 1,
// so the crowd's is put back) and get the shot's list as before. Only from a
// shot's start: Load sets it too, before the crowd is whole.

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <bit>
#include <cstdint>
#include <mutex>
#include <unordered_set>
#include "generated/band3_init.h"
#include "src/Hooks/detail.h"
#include "src/settings.h"

namespace {

// Character: the LOD it last drew at, and its forced one (-1 none)
constexpr uint32_t kChar_LastLod = 0x1EC;
constexpr uint32_t kChar_ForceLod = 0x1F0;

// WorldReflection::DrawShowing's on this thread
thread_local int t_reflecting = 0;

// WorldCrowd: force_3D_crowd, and its fullness (3D members, flat ones)
constexpr uint32_t kCrowd_Force3D = 0x5C;
constexpr uint32_t kCrowd_CharFullness = 0x60;
constexpr uint32_t kCrowd_FlatFullness = 0x64;

// CamShot::StartAnim's on this thread
thread_local int t_shot_start = 0;
// the crowds force_3d_crowd turned 3D
std::mutex g_forced_mutex;
std::unordered_set<uint32_t> g_forced;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

}  // namespace

REX_EXTERN(WorldCrowd__Force3DCrowd);
REX_EXTERN(WorldCrowd__SetFullness);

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

extern "C" void __imp__CamShot__StartAnim(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(CamShot__StartAnim)
{
    t_shot_start++;
    __imp__CamShot__StartAnim(ctx, base);
    t_shot_start--;
}

// WorldCrowd::Set3DCharList(this, const vector<pair<int, int>>&, Hmx::Object*)
extern "C" void __imp__WorldCrowd__Set3DCharList(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(WorldCrowd__Set3DCharList)
{
    const uint32_t crowd = ctx.r3.u32;
    if (t_shot_start > 0 && crowd) {
        const bool want = REXCVAR_GET(force_3d_crowd);
        const bool forced = REX_LOAD_U8(crowd + kCrowd_Force3D) != 0;
        bool ours;
        {
            std::lock_guard lock(g_forced_mutex);
            ours = g_forced.contains(crowd);
            if (want && !forced) g_forced.insert(crowd);
            if (!want && ours) g_forced.erase(crowd);
        }
        if (want && !forced) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = crowd;
            call.r4.u64 = 1;
            WorldCrowd__Force3DCrowd(call, base);
            REXLOG_DEBUG("force_3d_crowd: crowd {:08X} made 3D", crowd);
        } else if (!want && ours && forced) {
            const uint32_t flat = REX_LOAD_U32(crowd + kCrowd_FlatFullness);
            const uint32_t chars = REX_LOAD_U32(crowd + kCrowd_CharFullness);
            PPCContext call = CallContext(ctx);
            call.r3.u64 = crowd;
            call.r4.u64 = 0;
            WorldCrowd__Force3DCrowd(call, base);
            call = CallContext(ctx);
            call.r3.u64 = crowd;
            call.f1.f64 = std::bit_cast<float>(flat);
            call.f2.f64 = std::bit_cast<float>(chars);
            WorldCrowd__SetFullness(call, base);
            REXLOG_DEBUG("force_3d_crowd: crowd {:08X} back to the shots' 3D members", crowd);
        }
    }
    __imp__WorldCrowd__Set3DCharList(ctx, base);
}

extern "C" void __imp__WorldCrowd__dt(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(WorldCrowd__dt)
{
    {
        std::lock_guard lock(g_forced_mutex);
        g_forced.erase(ctx.r3.u32);
    }
    __imp__WorldCrowd__dt(ctx, base);
}
