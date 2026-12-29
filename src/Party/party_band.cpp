#include "party_band.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include "generated/band3_init.h"
#include "src/Game/Script.h"
#include "src/notices.h"

// Joining a song under way is the game's own: Start opens the player's
// overshell panel, they choose a part and a difficulty, and Game::AddPlayer
// gives them a highway. The one thing in the way is that the song pauses for
// everyone while any panel is asking (OvershellPanel::ShouldPause, which its
// script hands to Game::OvershellSetPaused), so that's told no while the only
// panels asking are those of players who aren't in the song yet. The game does
// the same near a song's end, where it can't be paused.
//
// Leaving is OvershellSlot::RemoveUser, which the panel's Drop Out ends in
// after its confirmation.
//
// Offsets are TU5's, from rb3-xenon (game/BandUser.h, meta_band/OvershellSlot.cpp).

REX_EXTERN(BandUserMgr__GetUserFromSlot);
REX_EXTERN(BandUserMgr__GetUserFromPad);
REX_EXTERN(OvershellSlot__GetUser);
REX_EXTERN(OvershellSlot__RemoveUser);
extern "C" void __imp__Game__OvershellSetPaused(PPCContext& ctx, uint8_t* base);

namespace band3::party_queue {

namespace {

constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
constexpr uint32_t kPads = Remote::kPlayers;
constexpr int kSlots = 4;
// a LocalBandUser's BandUser, a virtual base: GetUserFromPad returns the first
// and GetUserFromSlot the second
constexpr uint32_t kLocalBandUser_BandUser = 0x6C;
constexpr uint32_t kBandUser_TrackType = 16;
constexpr uint32_t kBandUser_ControllerType = 20;
constexpr uint32_t kBandUser_OvershellState = 32;
constexpr uint32_t kBandUser_Player = 0x8C;  // Player*, once they've a highway

constexpr uint32_t kState_JoinedDefault = 5;
constexpr uint32_t kState_ChooseDiff = 12;

// done choosing, on the parts screen or on the way into a song
bool Ready(uint32_t state) { return state == 14 || state == 15; }  // ReadyToPlay, ReadyToPlayWait

// OvershellSlotStateIDs where the panel asks the player something a guest is
// meant to answer. Not the ready ones: a song's players may still be in them.
bool Choosing(uint32_t state) {
    switch (state) {
        case 10:  // ChoosePart
        case 11:  // ChoosePartWait
        case kState_ChooseDiff:
        case 31:  // ChooseProfile
        case 37:  // OptionsDrumInSongSettings (which cymbals there are)
        case 38:  // OptionsDrumMessage
        case 40:  // ChooseDiffConfirm
        case 55:  // FirstTimeRG
        case 56:  // SecondTimeRG
        case 68:  // ChoosePartDenial
        case 78:  // ChoosePartWarn
        case 80:  // NotBattlePartWarn
            return true;
        default:
            return false;
    }
}

// where an open panel starts on a 720 high screen, a little above its frame
int PanelTop(uint32_t state) {
    switch (state) {
        case 6: return 126;  // the characters, under a portrait
        case 7: return 500;  // the first menu
        default: return 446;
    }
}

struct Shared {
    std::mutex mutex;
    std::array<BandMember, kPads> band{};
};
Shared& State() {
    static Shared shared;
    return shared;
}
std::atomic<bool> g_on{false}, g_no_fail{false}, g_keep_playing{false}, g_queue_screen{false},
    g_hide_song_list{false};
std::atomic<uint32_t> g_leaving{0};  // a bit for each pad asked to leave

// the band's four slots, as their views update; they live as long as the game
// (game thread)
std::array<uint32_t, kSlots> g_slots{};

// a stack below the hooked frame's, with the caller's r13
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x400;
    call.r13 = ctx.r13;
    return call;
}

std::array<uint32_t, kSlots> Users(const PPCContext& ctx, uint8_t* base, uint32_t mgr) {
    std::array<uint32_t, kSlots> users{};
    for (int slot = 0; slot < kSlots; slot++) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = mgr;
        call.r4.u64 = static_cast<uint32_t>(slot);
        BandUserMgr__GetUserFromSlot(call, base);
        users[static_cast<size_t>(slot)] = call.r3.u32;
    }
    return users;
}

void Say(const std::string& title, const std::string& line) {
    notices::Notice notice;
    notice.key = "party_band";
    notice.title = title;
    notice.line = line;
    notices::Post(std::move(notice));
}

void Leave(const PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t pad, int members) {
    const std::string who = "Player " + std::to_string(pad + 1);
    if (members <= 1) {
        Say(who + " is the only one in the band", "Someone else has to join first");
        return;
    }
    for (const uint32_t slot : g_slots) {
        if (!slot) continue;
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        if (call.r3.u32 != user) continue;
        REXLOG_INFO("Party queue: {} leaves the band", who);
        call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__RemoveUser(call, base);
        Say(who + " dropped out", "Press Start to join again");
        return;
    }
    REXLOG_WARN("Party queue: no slot of the band has {} to take out", who);
}

// the song's panels that are asking are all a newcomer's, and someone's playing
bool OnlyNewcomersChoosing(const PPCContext& ctx, uint8_t* base) {
    const uint32_t mgr = REX_LOAD_U32(kTheBandUserMgr);
    if (!mgr) return false;
    bool newcomer = false, playing = false;
    for (const uint32_t user : Users(ctx, base, mgr)) {
        if (!user) continue;
        const uint32_t state = REX_LOAD_U32(user + kBandUser_OvershellState);
        const bool in_song = REX_LOAD_U32(user + kBandUser_Player) != 0;
        if (in_song && (state == kState_JoinedDefault || Ready(state))) playing = true;
        else if (!in_song && (state == kState_JoinedDefault || Choosing(state) || Ready(state))) newcomer = true;
        else return false;  // the pause menu, or a controller that's gone
    }
    return newcomer && playing;
}

// The song list and its button hints are one panel. Without it the game draws
// the scene behind and the players' panels, which the queue screen goes with.
void HideSongList(PPCContext& ctx, uint8_t* base) {
    using Clock = std::chrono::steady_clock;
    static bool hidden = false;
    static Clock::time_point said{};
    const bool hide = g_hide_song_list.load(std::memory_order_relaxed);
    const auto now = Clock::now();
    // again now and then, as the panel may have been loaded since
    if (hide == hidden && (!hide || now - said < std::chrono::seconds(1))) return;
    hidden = hide;
    said = now;
    RunScriptInMainDir(ctx, base, hide ? "{song_select_panel set_showing FALSE}" : "{song_select_panel set_showing TRUE}");
}

}  // namespace

void SetBandRules(const BandRules& rules) {
    g_no_fail.store(rules.on && rules.no_fail, std::memory_order_relaxed);
    g_keep_playing.store(rules.on && rules.keep_playing, std::memory_order_relaxed);
    g_queue_screen.store(rules.on && rules.queue_screen, std::memory_order_relaxed);
    g_hide_song_list.store(rules.on && rules.hide_song_list, std::memory_order_relaxed);
    g_on.store(rules.on, std::memory_order_relaxed);
}

std::array<BandMember, kPads> Band() {
    std::lock_guard lock(State().mutex);
    return State().band;
}

BandPlace PlaceOf(uint32_t pad) {
    if (pad >= kPads || !g_on.load(std::memory_order_relaxed)) return {};
    std::lock_guard lock(State().mutex);
    return State().band[pad].place;
}

std::array<bool, kPads> PressingPads() {
    std::array<bool, kPads> joined{}, free{};
    const auto band = Band();
    for (size_t i = 0; i < kPads; i++) {
        joined[i] = band[i].place.known && band[i].place.joined;
        free[i] = joined[i] && !band[i].place.menu;
    }
    return QueueScreenUp() && std::ranges::find(free, true) != free.end() ? free : joined;
}

bool QueueScreenUp() { return g_queue_screen.load(std::memory_order_relaxed); }

bool OutOfBand(uint32_t pad) {
    const BandPlace place = PlaceOf(pad);
    return place.known && !place.joined;
}

bool NoFail() { return g_no_fail.load(std::memory_order_relaxed); }

void RequestLeave(int pad) {
    if (pad >= 0 && pad < static_cast<int>(kPads)) g_leaving.fetch_or(1u << pad);
}

void OnSlotUpdateView(uint32_t slot) {
    if (!slot || std::ranges::find(g_slots, slot) != g_slots.end()) return;
    const auto free = std::ranges::find(g_slots, 0u);
    if (free != g_slots.end()) *free = slot;
}

void RunBandFrame(PPCContext& ctx, uint8_t* base) {
    HideSongList(ctx, base);
    const uint32_t leaving = g_leaving.exchange(0);
    std::array<BandMember, kPads> band{};
    const uint32_t mgr = g_on.load(std::memory_order_relaxed) ? REX_LOAD_U32(kTheBandUserMgr) : 0;
    if (mgr) {
        const auto users = Users(ctx, base, mgr);
        std::array<uint32_t, kPads> of_pad{};
        int members = 0, found = 0;
        for (const uint32_t user : users) members += user ? 1 : 0;
        for (uint32_t pad = 0; pad < kPads; pad++) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = mgr;
            call.r4.u64 = pad;
            BandUserMgr__GetUserFromPad(call, base);
            if (!call.r3.u32) continue;
            const uint32_t user = call.r3.u32 + kLocalBandUser_BandUser;
            band[pad].place.known = true;
            const auto at = std::ranges::find(users, user);
            if (at == users.end()) continue;
            found++;
            of_pad[pad] = user;
            const uint32_t state = REX_LOAD_U32(user + kBandUser_OvershellState);
            band[pad].place = {true, true, Choosing(state), state == kState_ChooseDiff,
                               state != kState_JoinedDefault && !Ready(state)};
            band[pad].slot = static_cast<int>(at - users.begin());
            if (band[pad].place.menu) band[pad].panel_top = PanelTop(state);
            band[pad].controller = static_cast<int>(REX_LOAD_U32(user + kBandUser_ControllerType));
            band[pad].track = static_cast<int>(REX_LOAD_U32(user + kBandUser_TrackType));
        }
        // Someone in the band this can't place (an online player, or a game
        // laid out some other way): don't take anyone for a newcomer, whose
        // Start is let through, on the strength of that
        if (found < members) {
            static bool said = false;
            if (!said) REXLOG_WARN("Party queue: {} of the band's {} players have no controller here", members - found, members);
            said = true;
            for (BandMember& m : band) {
                if (!m.place.joined) m.place.known = false;
            }
        }
        for (uint32_t pad = 0; pad < kPads; pad++) {
            if (!(leaving & (1u << pad)) || !of_pad[pad]) continue;
            Leave(ctx, base, of_pad[pad], pad, members--);
        }
    }
    std::lock_guard lock(State().mutex);
    State().band = band;
}

}  // namespace band3::party_queue

// Game::OvershellSetPaused(bool): the overshell's say in whether the song is
// paused, given on every change to a panel
extern "C" REX_FUNC(Game__OvershellSetPaused) {
    using namespace band3::party_queue;
    if ((ctx.r4.u32 & 0xFF) && g_keep_playing.load(std::memory_order_relaxed) && OnlyNewcomersChoosing(ctx, base)) {
        ctx.r4.u64 = 0;
    }
    __imp__Game__OvershellSetPaused(ctx, base);
}
