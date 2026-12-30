#include "party_band.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <optional>
#include "src/sdk_compat/kernel.h"
#include <string>
#include <utility>
#include "generated/band3_init.h"
#include "band_picks.h"
#include "src/Game/Script.h"
#include "src/Hooks/head_to_head.h"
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
REX_EXTERN(OvershellSlot__SelectPartImpl);
REX_EXTERN(OvershellSlot__SelectDifficulty);
REX_EXTERN(OvershellPanel__CanGuitarPlayKeys);
extern "C" void __imp__Game__OvershellSetPaused(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__LocalUser__UserName_825238B0(PPCContext& ctx, uint8_t* base);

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
constexpr uint32_t kBandUser_PreferredScoreType = 28;
constexpr uint32_t kBandUser_OvershellState = 32;
constexpr uint32_t kBandUser_Player = 0x8C;  // Player*, once they've a highway

constexpr uint32_t kState_JoinedDefault = 5;
constexpr uint32_t kState_ChoosePart = 10;
constexpr uint32_t kState_ChoosePartWait = 11;  // for the others' parts to settle
constexpr uint32_t kState_ChooseDiff = 12;
constexpr uint32_t kState_ChooseDiffConfirm = 40;

constexpr uint32_t kOvershellSlot_Panel = 52;

constexpr uint32_t kTrackDrums = 0, kTrackGuitar = 1, kTrackBass = 2, kTrackVocals = 3, kTrackKeys = 4,
                   kTrackProKeys = 5;
constexpr uint32_t kScoreProDrums = 6;
constexpr uint32_t kControllerGuitar = 1, kControllerMic = 2, kControllerKeys = 3;

// done choosing, on the parts screen or on the way into a song
bool Ready(uint32_t state) { return state == 14 || state == 15; }  // ReadyToPlay, ReadyToPlayWait

// OvershellSlotStateIDs where the panel asks the player something a guest is
// meant to answer. Not the ready ones: a song's players may still be in them.
bool Choosing(uint32_t state) {
    switch (state) {
        case kState_ChoosePart:
        case kState_ChoosePartWait:
        case kState_ChooseDiff:
        case 31:  // ChooseProfile
        case 37:  // OptionsDrumInSongSettings (which cymbals there are)
        case 38:  // OptionsDrumMessage
        case kState_ChooseDiffConfirm:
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
    BandNames names;
    BandPicks picks;
    int start = 0;  // SetBandPicks'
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

// the OvershellSlot a player is in; 0 for none
uint32_t SlotOf(const PPCContext& ctx, uint8_t* base, uint32_t user) {
    for (const uint32_t slot : g_slots) {
        if (!slot) continue;
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        if (call.r3.u32 == user) return slot;
    }
    return 0;
}

void Leave(const PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t pad, int members) {
    const std::string who = "Player " + std::to_string(pad + 1);
    if (members <= 1) {
        Say(who + " is the only one in the band", "Have someone else join first");
        return;
    }
    const uint32_t slot = SlotOf(ctx, base, user);
    if (!slot) {
        REXLOG_WARN("Party queue: no slot of the band has {} to take out", who);
        return;
    }
    REXLOG_INFO("Party queue: {} leaves the band", who);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__RemoveUser(call, base);
    Say(who + " dropped out", "Press Start to rejoin");
}

// the choices made for each player from what they signed up for (game thread)
struct Chosen {
    std::optional<BandPick> pick;  // once their part is chosen, this song
    bool difficulty = false;       // that has been, or was left to them
    uint32_t state = 0;            // their panel's, and since when
    std::chrono::steady_clock::time_point since{};
    bool pro_drums = false, pro_keys = false;  // how they last played those
};

// what OvershellSlot's part list calls for a pick; false if it wouldn't offer it
bool ChoosePart(const PPCContext& ctx, uint8_t* base, uint32_t slot, uint32_t controller, const BandPick& pick,
                const Chosen& last) {
    uint32_t track = kTrackGuitar;
    switch (pick.part) {
        case Part::kBass: track = kTrackBass; break;
        case Part::kDrums: track = kTrackDrums; break;
        case Part::kVocals: track = kTrackVocals; break;
        case Part::kKeys: track = controller == kControllerKeys && last.pro_keys ? kTrackProKeys : kTrackKeys; break;
        default: break;
    }
    PPCContext call = CallContext(ctx);
    // Deluxe's lists offer both of these to anyone
    if (!head_to_head::DeluxeLists(call, base)) {
        if (track == kTrackVocals && controller != kControllerMic) return false;
        if (track == kTrackKeys && controller == kControllerGuitar) {
            call = CallContext(ctx);
            call.r3.u64 = REX_LOAD_U32(slot + kOvershellSlot_Panel);
            OvershellPanel__CanGuitarPlayKeys(call, base);
            if (!(call.r3.u32 & 0xFF)) return false;
        }
    }
    call = CallContext(ctx);
    call.r3.u64 = slot;
    call.r4.u64 = track;
    call.r5.u64 = pick.harmonies;
    call.r6.u64 = track == kTrackDrums && last.pro_drums;
    OvershellSlot__SelectPartImpl(call, base);
    return true;
}

// Answers the players' part and difficulty panels with what they signed up for.
void Choose(const PPCContext& ctx, uint8_t* base, const std::array<uint32_t, kPads>& users) {
    using Clock = std::chrono::steady_clock;
    // a panel still sliding in isn't ready for a choice
    constexpr auto kSettle = std::chrono::milliseconds(400);
    static std::array<Chosen, kPads> all;
    static int started = 0;
    BandPicks picks;
    int start;
    {
        std::lock_guard lock(State().mutex);
        picks = State().picks;
        start = State().start;
    }
    if (start != started) {
        started = start;
        for (Chosen& c : all) {
            c.pick.reset();
            c.difficulty = false;
        }
    }
    const auto now = Clock::now();
    for (uint32_t pad = 0; pad < kPads; pad++) {
        const uint32_t user = users[pad];
        if (!user) continue;
        Chosen& c = all[pad];
        const uint32_t track = REX_LOAD_U32(user + kBandUser_TrackType);
        if (REX_LOAD_U32(user + kBandUser_Player)) {
            if (track == kTrackDrums) c.pro_drums = REX_LOAD_U32(user + kBandUser_PreferredScoreType) == kScoreProDrums;
            if (track == kTrackKeys || track == kTrackProKeys) c.pro_keys = track == kTrackProKeys;
        }
        const uint32_t state = REX_LOAD_U32(user + kBandUser_OvershellState);
        if (state != c.state) {
            c.state = state;
            c.since = now;
        }
        const bool part = state == kState_ChoosePart && !c.pick && picks[pad];
        const bool difficulty = state == kState_ChooseDiff && c.pick && !c.difficulty;
        if ((!part && !difficulty) || now - c.since < kSettle) continue;
        const uint32_t slot = SlotOf(ctx, base, user);
        if (!slot) continue;
        if (part) {
            c.pick = picks[pad];
            const bool offered = ChoosePart(ctx, base, slot, REX_LOAD_U32(user + kBandUser_ControllerType), *c.pick, c);
            REXLOG_INFO("Party queue: player {} {} {}", pad + 1, offered ? "plays" : "can't play", PartName(c.pick->part));
            continue;
        }
        c.difficulty = true;
        // not for another part, chosen after going back
        if (c.pick->difficulty == kNoDifficulty || PartOfTrack(static_cast<int>(track)) != c.pick->part) continue;
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        call.r4.u64 = static_cast<uint32_t>(c.pick->difficulty);
        OvershellSlot__SelectDifficulty(call, base);
    }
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

// the instrument this controller's player has chosen; none for one who isn't in
// the band, or is still choosing (they've the last song's until then)
std::optional<Part> PartOnPad(const PPCContext& ctx, uint8_t* base, uint32_t mgr, uint32_t pad) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = mgr;
    call.r4.u64 = pad;
    BandUserMgr__GetUserFromPad(call, base);
    if (!call.r3.u32) return std::nullopt;
    const uint32_t user = call.r3.u32 + kLocalBandUser_BandUser;
    const auto users = Users(ctx, base, mgr);
    if (std::ranges::find(users, user) == users.end()) return std::nullopt;
    const uint32_t state = REX_LOAD_U32(user + kBandUser_OvershellState);
    if (state == kState_ChoosePart || state == kState_ChoosePartWait) return std::nullopt;
    return PartOfTrack(static_cast<int>(REX_LOAD_U32(user + kBandUser_TrackType)));
}

// LocalUser::GetPadNum(LocalUser*), its first virtual; the macro calls with `ctx`
uint32_t PadNum(PPCContext ctx, uint8_t* base, uint32_t local_user) {
    ctx.r3.u64 = local_user;
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(local_user)));
    return ctx.r3.u32;
}

// the guest the queue has on this controller's instrument; empty for none
std::string GuestOnPad(const PPCContext& ctx, uint8_t* base, uint32_t pad) {
    const uint32_t mgr = REX_LOAD_U32(kTheBandUserMgr);
    if (!mgr || pad >= kPads) return {};
    const auto part = PartOnPad(ctx, base, mgr, pad);
    if (!part) return {};
    // with two on an instrument, the first is the guest's
    for (uint32_t p = 0; p < pad; p++) {
        if (PartOnPad(ctx, base, mgr, p) == part) return {};
    }
    std::lock_guard lock(State().mutex);
    return State().names[static_cast<size_t>(*part)];
}

// `name` where the game can read it, until this controller's next
uint32_t GuestText(uint8_t* base, uint32_t pad, const std::string& name) {
    constexpr uint32_t kSize = 256;
    static uint32_t buffers = 0;  // the game's thread alone asks
    if (!buffers) buffers = band3::sdk::SystemHeap()->SystemHeapAlloc(kSize * kPads, 4);
    if (!buffers) return 0;
    const uint32_t at = buffers + pad * kSize;
    // whole characters only
    size_t length = std::min<size_t>(name.size(), kSize - 1);
    while (length < name.size() && length > 0 && (static_cast<uint8_t>(name[length]) & 0xC0) == 0x80) length--;
    std::memcpy(base + at, name.data(), length);
    base[at + length] = 0;
    return at;
}

}  // namespace

void SetBandPicks(const BandPicks& picks, int start) {
    std::lock_guard lock(State().mutex);
    State().picks = picks;
    State().start = start;
}

void SetBandNames(BandNames names) {
    std::lock_guard lock(State().mutex);
    State().names = std::move(names);
}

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
            band[pad].ready = Ready(state);
            band[pad].slot = static_cast<int>(at - users.begin());
            if (band[pad].place.menu) band[pad].panel_top = PanelTop(state);
            band[pad].controller = static_cast<int>(REX_LOAD_U32(user + kBandUser_ControllerType));
            band[pad].track = static_cast<int>(REX_LOAD_U32(user + kBandUser_TrackType));
            band[pad].picked = state == kState_ChoosePartWait || state == kState_ChooseDiff ||
                               state == kState_ChooseDiffConfirm || Ready(state);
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
            of_pad[pad] = 0;
        }
        Choose(ctx, base, of_pad);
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

// LocalUser::UserName(LocalUser*) -> const char*, from the User it derives from:
// the name on a player's panel, highway and results. The guest's on their
// instrument, while the party queue has one there.
extern "C" REX_FUNC(LocalUser__UserName_825238B0) {
    using namespace band3::party_queue;
    if (g_on.load(std::memory_order_relaxed)) {
        constexpr uint32_t kLocalUser_User = 16;
        const uint32_t pad = PadNum(CallContext(ctx), base, ctx.r3.u32 - kLocalUser_User);
        if (const std::string name = GuestOnPad(ctx, base, pad); !name.empty()) {
            if (const uint32_t text = GuestText(base, pad, name)) {
                ctx.r3.u64 = text;
                return;
            }
        }
    }
    __imp__LocalUser__UserName_825238B0(ctx, base);
}
