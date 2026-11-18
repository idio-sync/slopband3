#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <cstring>

// Game bugs RB3Enhanced fixes (source/rb3enhanced.c and its hooks), fixed the
// same way here. Addresses are RB3E's Xbox 360 TU5 ones
// (include/ports_xbox360.h), which match this project's function map.

// HitTracker::RGFret(HitTracker*, int string, int fret): a debug count of the
// pro guitar notes hit, by string and fret, that nothing reads. Its table has
// 20 frets a string, so a 22-fret guitar's notes count into the next string's
// and, on the high E string, past the table's end into whatever follows it.
// RB3E takes this for the cause of the old 22-fret crashes and skips the count,
// as this does.
extern "C" REX_FUNC(HitTracker__RGFret) {}

extern "C" void __imp__VoiceBeat__Reset(PPCContext& ctx, uint8_t* base);

// VoiceBeat::Reset(VoiceBeat*) sets the doubles before and after
// mVoiceEnergy (+0x128) and mFullBandEnergy (+0x130), but not those two. Left
// as whatever the memory held, a NaN never eases back to 0, and talkies (spoken
// vocal phrases) can't be hit for the rest of the song: RB3E's "talky bug". It
// clears them after the reset, as this does.
extern "C" REX_FUNC(VoiceBeat__Reset) {
    const uint32_t voice_beat = ctx.r3.u32;
    __imp__VoiceBeat__Reset(ctx, base);
    if (voice_beat) {
        *rex::memory::GuestPtr<rex::BE<uint64_t>*>(base, voice_beat + 0x128) = 0;  // 0.0
        *rex::memory::GuestPtr<rex::BE<uint64_t>*>(base, voice_beat + 0x130) = 0;
    }
}

extern "C" void __imp__BandDirector__Enter(PPCContext& ctx, uint8_t* base);
// deque<pair<LightPreset::KeyframeCmd, float>>::clear
REX_EXTERN(stlpmtx_std__deque_stlpmtx_std_pair_LightPreset_KeyframeCmd_float_stlpmtx_std_StlNodeAlloc_stlpmtx_std_pair_LightPreset);

namespace {
// LightPreset::sManualEvents: the venue's next/prev/first lighting cues, played
// in order as the song reaches them
constexpr uint32_t kLightPresetManualEvents = 0x82CC6E98;
}  // namespace

// BandDirector::Enter(BandDirector*): a song's band director starting. The game
// only empties LightPreset::sManualEvents in the Milo editor, so after a song
// is restarted or quit partway, its cues stay queued ahead of the next song's,
// which wait behind them: the venue's lights (and the Stage Kits that follow
// them) stick until the song catches up. RB3E empties the queue here, before
// the song sets anything up, as this does.
extern "C" REX_FUNC(BandDirector__Enter) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    call.r3.u64 = kLightPresetManualEvents;
    stlpmtx_std__deque_stlpmtx_std_pair_LightPreset_KeyframeCmd_float_stlpmtx_std_StlNodeAlloc_stlpmtx_std_pair_LightPreset(call, base);
    __imp__BandDirector__Enter(ctx, base);
}

extern "C" void __imp__BandDirector__SetFog(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__rex_sub_82521C80(PPCContext& ctx, uint8_t* base);

namespace {
thread_local bool t_setting_fog = false;
}  // namespace

// BandDirector::SetFog(BandDirector*, Symbol) only sends the venue's fog to
// the Stage Kits when the game sees one as a controller (rex_sub_82521C80,
// whether JoypadStageKitPadNum finds a pad). The colours and strobe go out
// either way, and band3's kits (src/Lights) take every command at
// JoypadStageKitSetRaw, pad or not, so fog never reached a Pico kit. RB3E NOPs
// that check (its PORT_STAGEKIT_EXISTS); here it answers yes for SetFog alone.
extern "C" REX_FUNC(BandDirector__SetFog) {
    t_setting_fog = true;
    __imp__BandDirector__SetFog(ctx, base);
    t_setting_fog = false;
}

extern "C" REX_FUNC(rex_sub_82521C80) {
    if (t_setting_fog) {
        ctx.r3.u64 = 1;
        return;
    }
    __imp__rex_sub_82521C80(ctx, base);
}

extern "C" void __imp__RndPropAnim__SetFrame(PPCContext& ctx, uint8_t* base);

namespace {
// RndPropAnim's Hmx::Object::mName: RndAnimatable (0x10), the keys' list, the
// last frame and flags, then the Object (+0x24) with its name 0x18 into it
constexpr uint32_t kRndPropAnim_Name = 0x3C;
}  // namespace

// RndPropAnim::SetFrame(RndPropAnim*, float frame, float blend): the
// overshell's slot_positions.anim lays out the players' slots, frame 0 for the
// overshell's own layout. Playing a part the controller isn't made for (drums
// on a keyboard, say), a song's pause menu sets a frame where its menu isn't
// shown, so pausing shows nothing (RB3E issue #2). RB3E sets frame 2 for any
// frame but 0, which shows it, as this does.
extern "C" REX_FUNC(RndPropAnim__SetFrame) {
    const uint32_t anim = ctx.r3.u32;
    if (anim && ctx.f1.f64 != 0.0) {
        const uint32_t name = *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, anim + kRndPropAnim_Name);
        if (name && std::strcmp(rex::memory::GuestPtr<const char*>(base, name), "slot_positions.anim") == 0) {
            ctx.f1.f64 = 2.0;
            ctx.f2.f64 = 1.0;
        }
    }
    __imp__RndPropAnim__SetFrame(ctx, base);
}
