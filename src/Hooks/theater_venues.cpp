#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include "src/Game/Symbol.h"

// Theater venues (RB1/RB2's theater_NN, imported as new venues under
// world/venue/theater/). RB3 dropped theaters, so the name-to-class lookups
// it keeps don't know them:
//   GetVenuePath(FilePath&, const char* venue) finds the venue's folder by the
//   first of gVenues ("arena", "big_club", "festival", "small_club", "video")
//   in its name, and gives "none" for any other name;
//   BandCharDesc::NameToDrumVenue(Symbol* out, const char* venue) picks the
//   drum kit the same way, small_club for an unknown name.
// A theater name that holds none of RB3's classes goes to world/venue/theater/
// and gets the big club kit; every other name runs as before.

extern "C" void __imp__GetVenuePath(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandCharDesc__NameToDrumVenue(PPCContext& ctx, uint8_t* base);

namespace {

// const char* gVenues[] in the xex (GetVenuePath: lis r11,-32057; lwz -16340(r11))
constexpr uint32_t kGVenues = 0x82C6C02C;
const char* const kRb3Classes[] = { "arena", "big_club", "festival", "small_club", "video" };

bool IsTheater(const uint8_t* base, uint32_t name_addr) {
    if (!name_addr) return false;
    const char* name = reinterpret_cast<const char*>(base + name_addr);
    if (!std::strstr(name, "theater")) return false;
    for (const char* c : kRb3Classes)
        if (std::strstr(name, c)) return false;  // RB3's own lookup finds it
    return true;
}

}  // namespace

// GetVenuePath(r3 = FilePath&, r4 = venue name): for a theater, gVenues[0] is
// "theater" for the one call, so the original builds world/venue/theater/<name>/<name>.milo
// with its own file root handling
extern "C" REX_FUNC(GetVenuePath) {
    if (!IsTheater(base, ctx.r4.u32)) {
        __imp__GetVenuePath(ctx, base);
        return;
    }
    const uint32_t theater = band3::Symbol(ctx, base, "theater").value(base);
    if (!theater) {
        __imp__GetVenuePath(ctx, base);
        return;
    }
    auto* slot = rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, kGVenues);
    const uint32_t saved = *slot;
    *slot = theater;
    __imp__GetVenuePath(ctx, base);
    *slot = saved;
}

// NameToDrumVenue(r3 = Symbol* out, r4 = venue name): a theater gets the big club kit
extern "C" REX_FUNC(BandCharDesc__NameToDrumVenue) {
    if (IsTheater(base, ctx.r4.u32)) {
        if (const uint32_t big_club = band3::Symbol(ctx, base, "big_club").value(base))
            ctx.r4.u64 = big_club;
    }
    __imp__BandCharDesc__NameToDrumVenue(ctx, base);
}
