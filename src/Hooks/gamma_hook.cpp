// The game's display gamma ramp as its D3D writes it to the GPU
// (src/Render/guest_gamma.h): D3D__SetRawGammaRamp(device, raw) at
// 0x82868848, whose ramp is read before the call puts it in the ring.

#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <mutex>
#include <optional>

#include "generated/band3_init.h"
#include "src/Render/guest_gamma.h"
#include "src/Render/raw_gamma.h"

namespace band3::render {

namespace {
std::mutex g_mutex;
std::optional<GammaRamp> g_ramp;
}  // namespace

void NoteGuestGamma(const GammaRamp& ramp) {
    std::lock_guard lock(g_mutex);
    g_ramp = ramp;
}

std::optional<GammaRamp> GuestGamma() {
    std::lock_guard lock(g_mutex);
    return g_ramp;
}

}  // namespace band3::render

extern "C" void __imp__D3D__SetRawGammaRamp(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(D3D__SetRawGammaRamp) {
    if (const uint32_t raw = ctx.r4.u32) {
        band3::render::NoteGuestGamma(band3::render::RawGammaRampTable(base + raw));
    }
    __imp__D3D__SetRawGammaRamp(ctx, base);
}
