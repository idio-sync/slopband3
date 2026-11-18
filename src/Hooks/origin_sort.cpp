#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

// RB3Enhanced's song sources (source/SongSort.c): the Music Library's sort by
// source groups songs by RecentCmp's type, which the game only has for its own
// origins (rb3, rb2, rb1, the Green Day and LEGO track packs...). Any other
// game_origin, Rock Band 3 Deluxe's rb4, rivals, the customs' and so on, falls
// to the DLC, disc or Rock Band Network group. As RB3E does, each origin the
// game doesn't know gets a type of its own from 10 up, the first time a song
// with it is sorted, and the type gives the origin back for the group's header.
// Addresses are RB3E's Xbox 360 TU5 ones (include/ports_xbox360.h).

extern "C" void __imp__RecentCmp__OriginToRecentType(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__RecentCmp__RecentTypeToOrigin(PPCContext& ctx, uint8_t* base);

namespace {

constexpr int32_t kFirstType = 10;
constexpr size_t kMaxOrigins = 512;

// the origins the game's own types cover, which keep them
constexpr const char* kGameOrigins[] = {
    "rb1", "rb2", "rb3", "greenday", "pearljam", "lego", "rb1_dlc", "rb3_dlc", "ugc_plus",
};

std::mutex g_mutex;
// the other origins, as their Symbols' strings (a Symbol is the same string
// wherever it's made), each one's type kFirstType + its index
std::vector<uint32_t> g_origins;
bool g_full_logged = false;

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : nullptr;
}

}  // namespace

// RecentCmp::OriginToRecentType(Symbol origin) -> int, the Symbol's string in r3
extern "C" REX_FUNC(RecentCmp__OriginToRecentType) {
    const uint32_t origin = ctx.r3.u32;
    const char* name = GuestStr(base, origin);
    if (name && *name) {
        bool game_origin = false;
        for (const char* known : kGameOrigins) {
            if (std::strcmp(name, known) == 0) {
                game_origin = true;
                break;
            }
        }
        if (!game_origin) {
            std::lock_guard lock(g_mutex);
            for (size_t i = 0; i < g_origins.size(); i++) {
                if (g_origins[i] == origin) {
                    ctx.r3.s64 = kFirstType + static_cast<int32_t>(i);
                    return;
                }
            }
            if (g_origins.size() < kMaxOrigins) {
                g_origins.push_back(origin);
                REXLOG_DEBUG("song sources: {} sorts as source {}", name,
                             kFirstType + g_origins.size() - 1);
                ctx.r3.s64 = kFirstType + static_cast<int32_t>(g_origins.size() - 1);
                return;
            }
            if (!g_full_logged) {
                g_full_logged = true;
                REXLOG_WARN("song sources: over {} sources, {} and later ones sort with the "
                            "game's own", kMaxOrigins, name);
            }
        }
    }
    __imp__RecentCmp__OriginToRecentType(ctx, base);
}

// RecentCmp::RecentTypeToOrigin(Symbol* out, int type) -> Symbol*
extern "C" REX_FUNC(RecentCmp__RecentTypeToOrigin) {
    const int32_t type = ctx.r4.s32;
    if (type >= kFirstType) {
        uint32_t origin = 0;
        {
            std::lock_guard lock(g_mutex);
            const size_t index = static_cast<size_t>(type - kFirstType);
            if (index < g_origins.size()) origin = g_origins[index];
        }
        if (origin) {
            *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, ctx.r3.u32) = origin;
            return;
        }
    }
    __imp__RecentCmp__RecentTypeToOrigin(ctx, base);
}
