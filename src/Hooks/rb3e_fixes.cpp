#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>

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
        *rex::memory::GuestPtr<rex::be<uint64_t>*>(base, voice_beat + 0x128) = 0;  // 0.0
        *rex::memory::GuestPtr<rex::be<uint64_t>*>(base, voice_beat + 0x130) = 0;
    }
}
