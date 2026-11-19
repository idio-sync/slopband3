#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include <cstdint>
#include <cstring>
#include "generated/band3_init.h"

// Each sound cue the game plays, at debug level (log_level debug): Sequence::Play
// (Sfx and the group sequences), so a test can see which cues fired, e.g. the
// classic sounds of ingame_sounds.

extern "C" void __imp__Sequence__Play(PPCContext& ctx, uint8_t* base);

namespace {
constexpr uint32_t kObject_Name = 0x18;  // Hmx::Object's const char*, Sequence's first base
}

// Sequence::Play(this, float volume, float pan, float transpose)
extern "C" REX_FUNC(Sequence__Play) {
    if (ctx.r3.u32) {
        const uint32_t name = REX_LOAD_U32(ctx.r3.u32 + kObject_Name);
        if (name) {
            const char* s = reinterpret_cast<const char*>(base + name);
            REXLOG_DEBUG("Sound: {}", std::string_view(s, strnlen(s, 128)));
        }
    }
    __imp__Sequence__Play(ctx, base);
}
