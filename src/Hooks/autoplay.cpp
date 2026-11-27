#include "src/Hooks/autoplay.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include <string>
#include "generated/band3_init.h"
#include "src/Game/guest_layout.h"
#include "src/Hooks/casual_timing.h"
#include "src/settings.h"

// The autoplay setting. When a song starts, GemPlayer::Start (guitar, bass,
// drums, keys, pro guitar) and VocalPlayer::Start set each player's autoplay
// from its BandUser, which only the game's debug menus change. With the setting
// on, every player is switched to autoplay right after, through the same
// SetAutoplay the debug menus use (rb3-xenon, src/band3/game/GemPlayer.cpp and
// VocalPlayer.cpp); with autoplay_players, the players in those band slots.
// Either changed during a song switches the players then. GemPlayer::Start also
// tells casual timing a song is starting (src/Hooks/casual_timing.h).

extern "C" void __imp__GemPlayer__Start(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__VocalPlayer__Start(PPCContext& ctx, uint8_t* base);
REX_EXTERN(GemPlayer__SetAutoplay);
REX_EXTERN(VocalPlayer__SetAutoplay);
REX_EXTERN(Player__GetSlot);

namespace {

namespace guest = band3::guest;

// a stack below the hooked function's frame, with the caller's r13
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

int Slot(const PPCContext& ctx, uint8_t* base, uint32_t player) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = player;
    Player__GetSlot(call, base);
    return call.r3.s32;
}

// the player at `player` plays itself, by the settings
bool Wanted(const PPCContext& ctx, uint8_t* base, uint32_t player) {
    if (REXCVAR_GET(autoplay)) return true;
    const std::string& list = REXCVAR_GET(autoplay_players);
    return !list.empty() && band3::autoplay::Listed(list, Slot(ctx, base, player));
}

void SetAutoplay(const PPCContext& ctx, uint8_t* base, uint32_t player, bool vocals, bool on) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = player;
    call.r4.u64 = on ? 1 : 0;
    if (vocals) {
        VocalPlayer__SetAutoplay(call, base);
    } else {
        GemPlayer__SetAutoplay(call, base);
    }
}

}  // namespace

bool band3::autoplay::Listed(std::string_view list, int slot) {
    size_t start = 0;
    while (start <= list.size()) {
        size_t end = list.find(',', start);
        if (end == std::string_view::npos) end = list.size();
        std::string_view item = list.substr(start, end - start);
        while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
        while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
        if (item.size() == 1 && item[0] == static_cast<char>('1' + slot)) return true;
        start = end + 1;
    }
    return false;
}

void band3::autoplay::RunFrame(PPCContext& ctx, uint8_t* base) {
    // what the players were last switched to, as the settings said it;
    // compared each frame without copying the list unless it changed
    static bool applied_all = false;
    static std::string applied_list;
    const bool all = REXCVAR_GET(autoplay);
    const std::string& list = REXCVAR_GET(autoplay_players);
    if (all == applied_all && list == applied_list) return;
    applied_all = all;
    applied_list = list;
    // between songs nothing is switched: the next song's Start reads the settings
    guest::ForEachBandPlayer(base, [&](uint32_t player) {
        const uint32_t user = REX_LOAD_U32(player + guest::kPlayerUser);
        if (!user) return;
        const bool on = Wanted(ctx, base, player);
        SetAutoplay(ctx, base, player,
                    REX_LOAD_U32(user + guest::kBandUserTrackType) == guest::kTrackVocals, on);
        REXLOG_INFO("autoplay: band slot {} {}", Slot(ctx, base, player) + 1, on ? "on" : "off");
    });
}

extern "C" REX_FUNC(GemPlayer__Start)
{
    const uint32_t player = ctx.r3.u32;
    __imp__GemPlayer__Start(ctx, base);
    band3::casual_timing::OnSongStart();
    if (!Wanted(ctx, base, player)) return;
    SetAutoplay(ctx, base, player, false, true);
}

extern "C" REX_FUNC(VocalPlayer__Start)
{
    const uint32_t player = ctx.r3.u32;
    __imp__VocalPlayer__Start(ctx, base);
    if (!Wanted(ctx, base, player)) return;
    SetAutoplay(ctx, base, player, true, true);
}
