// The game's envelope generator deleted while XAudio2 still holds it; the rule
// and why are in voice_gc.h.

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>

#include <atomic>
#include <cstdint>

#include "generated/band3_init.h"
#include "src/Hooks/voice_gc.h"

namespace {

std::atomic<uint64_t> g_released{0};

}  // namespace

// EnvelopeGenerator's deleting destructor (its vtable 0x82197AC4, slot 14):
// r3 the generator, r4 the flags; returns the generator. Called by
// CXAPOBase::Release at a count of 0, and by the voice thread's delete.
extern "C" void __imp__EnvelopeGenerator__sdtor(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(EnvelopeGenerator__sdtor) {
    using namespace band3::voice_gc;
    const uint32_t self = ctx.r3.u32;
    if (!self || DropReference(reinterpret_cast<uint32_t*>(REX_RAW_ADDR(self + kRefCount)),
                               ctx.r4.u32) == Delete::kRun) {
        __imp__EnvelopeGenerator__sdtor(ctx, base);
        return;
    }
    const uint64_t n = ++g_released;
    if (n == 1) {
        REXLOG_INFO("Voice cleanup: the envelope generator at {:08X} was deleted while XAudio2 "
                    "still held it; dropped the game's reference instead, so XAudio2's "
                    "Release frees it",
                    self);
    } else {
        REXLOG_DEBUG("Voice cleanup: envelope generator {:08X} released, not deleted ({} so far)",
                     self, n);
    }
    ctx.r3.u64 = self;
}
