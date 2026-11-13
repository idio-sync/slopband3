#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>
#include <map>
#include <mutex>
#include <utility>
#include "generated/band3_init.h"
#include "src/Game/Symbol.h"
#include "src/settings.h"

// Several players on one part (duplicate_parts): two guitarists, two drummers.
// Design: docs/superpowers/specs/2026-11-13-duplicate-parts-design.md. RB3Enhanced
// is prototyping the same on the Wii (its instrument-duplication-new branch).
//
// Joining: any instrument joins any player slot, and a third guitar can join. A
// part someone has stays selectable in Quickplay (songs and setlists), outside
// battles, while the band isn't online. Loading: a second player of a part
// shares its track and plays a copy of its note chart, so each hits their own
// notes. Sharing a track leaves difficulty, overdrive, stars and the part's
// audio with the part's first player; a track of their own per player (the
// design's step 2) replaces it.

namespace {

constexpr uint32_t kTheGameMode = 0x82E02530;       // GameMode*
constexpr uint32_t kTheMetaPerformer = 0x82DFE954;  // MetaPerformer* (MetaPerformer::Current)
constexpr uint32_t kTheNetSession = 0x82CBFAF8;     // NetSession*
// GameMode: mMode (Symbol) +28
constexpr uint32_t kGameModeMode = 28;
// NetSession: mState +104 (3-6 joining or in an online game), mOnlineEnabled +108
constexpr uint32_t kNetSessionState = 104;
constexpr uint32_t kNetSessionOnlineEnabled = 108;

uint8_t* GuestBase() { return rex::system::kernel_memory()->virtual_membase(); }

uint32_t Load32(uint8_t* base, uint32_t addr) { return REX_LOAD_U32(addr); }

// the band is online, or can be joined online (NetSession::IsLocal's tests): its
// peers build their own tracks and would fail a doubled part's song
bool Online(uint8_t* base) {
    const uint32_t session = Load32(base, kTheNetSession);
    if (!session) return false;
    const int32_t state = static_cast<int32_t>(Load32(base, session + kNetSessionState));
    return (state >= 3 && state <= 6) || REX_LOAD_U8(session + kNetSessionOnlineEnabled) != 0;
}

// players may join with any instrument in any slot
bool JoinAllowed(uint8_t* base) { return REXCVAR_GET(duplicate_parts) && !Online(base); }

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(uint32_t r1, const PPCRegister& r13) {
    PPCContext call{};
    call.r1.u64 = r1 - 0x400;
    call.r13 = r13;
    return call;
}

REX_EXTERN(GameMode__InMode);
REX_EXTERN(MetaPerformer__HasBattle);

// GameMode::InMode("qp_coop"): Quickplay, songs and setlists (a mode's parents count)
bool InQuickplay(uint8_t* base, uint32_t r1, const PPCRegister& r13) {
    const uint32_t mode = Load32(base, kTheGameMode);
    if (!mode) return false;
    PPCContext call = CallContext(r1, r13);
    const uint32_t qp_coop = band3::Symbol(call, base, "qp_coop").value(base);
    if (!qp_coop) return false;
    call = CallContext(r1, r13);
    call.r3.u64 = mode;
    call.r4.u64 = qp_coop;
    GameMode__InMode(call, base);
    if (call.r3.u32 & 0xFF) return true;

    // once a mode: which one turned it down
    static std::mutex mutex;
    static uint32_t logged = 0;
    const uint32_t current = Load32(base, mode + kGameModeMode);
    std::lock_guard lock(mutex);
    if (current != logged) {
        logged = current;
        const char* name = current ? rex::memory::GuestPtr<const char*>(base, current) : "";
        REXLOG_INFO("duplicate_parts: parts aren't shared in game mode {}", name);
    }
    return false;
}

// MetaPerformer::HasBattle: the song is a battle
bool InBattle(uint8_t* base, uint32_t r1, const PPCRegister& r13) {
    const uint32_t performer = Load32(base, kTheMetaPerformer);
    if (!performer) return false;
    PPCContext call = CallContext(r1, r13);
    call.r3.u64 = performer;
    MetaPerformer__HasBattle(call, base);
    return call.r3.u32 & 0xFF;
}

// a part someone has may be picked again
bool ShareAllowed(uint8_t* base, uint32_t r1, const PPCRegister& r13) {
    return JoinAllowed(base) && InQuickplay(base, r1, r13) && !InBattle(base, r1, r13);
}

}  // namespace

// Joining ---------------------------------------------------------------------

extern "C" void __imp__OvershellSlot__IsValidControllerType(PPCContext& ctx, uint8_t* base);

// OvershellSlot::IsValidControllerType(ControllerType): the overshell's script
// gives each player slot the instruments it takes; any instrument takes any slot
extern "C" REX_FUNC(OvershellSlot__IsValidControllerType) {
    if (JoinAllowed(base)) {
        ctx.r3.u64 = 1;
        return;
    }
    __imp__OvershellSlot__IsValidControllerType(ctx, base);
}

// OvershellPanel::RefreshJoinableUsers, after reading a joining player's
// controller type: r19 is the band's guitars and pro guitars, and a guitar or
// pro guitar can't join once there are two. With no count, it can.
void DuplicatePartsJoinHook(PPCRegister& r19) {
    if (JoinAllowed(GuestBase())) r19.u64 = 0;
}

// Choosing a part -------------------------------------------------------------

// OvershellPartSelectProvider::IsActive(int), after its loop's
// RepresentSamePart(part, other player's track type): r3 true takes the part off
// the list. Its other RepresentSamePart, career's required part, stays.
void DuplicatePartsPartTakenHook(PPCRegister& r1, PPCRegister& r13, PPCRegister& r3) {
    if (!(r3.u32 & 0xFF)) return;
    if (ShareAllowed(GuestBase(), r1.u32, r13)) r3.u64 = 0;
}

// OvershellSlot::ShowChoosePartWait, after its `li r4,11`: a player who picked a
// part goes on to its difficulty (12) instead of waiting for the band's parts to
// settle (11), where two players on one part would be told to pick again
void DuplicatePartsChooseDiffHook(PPCRegister& r1, PPCRegister& r13, PPCRegister& r4) {
    if (ShareAllowed(GuestBase(), r1.u32, r13)) r4.s64 = 12;
}

// Loading a song --------------------------------------------------------------

extern "C" void __imp__PlayerTrackConfigList__TrackNumOfExactType(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemTrackResourceManager__GetFreeSmasherPlate(PPCContext& ctx, uint8_t* base);
REX_EXTERN(GameGemDB__Duplicate);
REX_EXTERN(GameGemList__Reset);

namespace {
// PlayerTrackConfigList: mTrackTypes vector<TrackType> (+24 begin, +28 end)
constexpr uint32_t kTrackTypesBegin = 24;
constexpr uint32_t kTrackTypesEnd = 28;
// GemTrackResourceManager: vector<SmasherPlateInfo> (+52 begin, +56 end), 20-byte
// entries: plate RndDir* +8, TrackInstrument +12
constexpr uint32_t kPlatesBegin = 52;
constexpr uint32_t kPlatesEnd = 56;
constexpr uint32_t kPlateSize = 20;
constexpr uint32_t kPlateDir = 8;
constexpr uint32_t kPlateInst = 12;
constexpr int32_t kInstPending = -2;
// SongData: vector<GameGemDB*> +0xB0, one per track; GameGemDB: vector<GameGemList*> +0
constexpr uint32_t kSongDataGemDBs = 0xB0;

// the first player slot seen on each (SongData, track): it plays the song's chart
std::mutex g_gem_mutex;
std::map<std::pair<uint32_t, uint32_t>, uint32_t> g_track_owner;
}  // namespace

// PlayerTrackConfigList::TrackNumOfExactType(TrackType): when every track of the
// type is taken, the first one, shared, instead of -1 (which fails the song's
// load: "Couldn't create track of type")
extern "C" REX_FUNC(PlayerTrackConfigList__TrackNumOfExactType) {
    const uint32_t list = ctx.r3.u32;
    const int32_t type = ctx.r4.s32;
    __imp__PlayerTrackConfigList__TrackNumOfExactType(ctx, base);
    if (!REXCVAR_GET(duplicate_parts) || ctx.r3.s32 != -1) return;
    const uint32_t begin = Load32(base, list + kTrackTypesBegin);
    const uint32_t end = Load32(base, list + kTrackTypesEnd);
    for (uint32_t i = 0; begin + i * 4 < end; i++) {
        if (static_cast<int32_t>(Load32(base, begin + i * 4)) == type) {
            REXLOG_INFO("duplicate_parts: track type {} shares track {}", type, i);
            ctx.r3.s64 = i;
            return;
        }
    }
}

// GemTrackResourceManager::GetFreeSmasherPlate(TrackInstrument): the pool has one
// strikeline (smasher plate) per instrument; a second track of it shares it
extern "C" REX_FUNC(GemTrackResourceManager__GetFreeSmasherPlate) {
    const uint32_t mgr = ctx.r3.u32;
    const int32_t inst = ctx.r4.s32;
    __imp__GemTrackResourceManager__GetFreeSmasherPlate(ctx, base);
    if (!REXCVAR_GET(duplicate_parts) || ctx.r3.u32 != 0 || inst == kInstPending) return;
    const uint32_t end = Load32(base, mgr + kPlatesEnd);
    for (uint32_t e = Load32(base, mgr + kPlatesBegin); e < end; e += kPlateSize) {
        if (static_cast<int32_t>(Load32(base, e + kPlateInst)) == inst) {
            ctx.r3.u64 = Load32(base, e + kPlateDir);
            return;
        }
    }
}

// NewTrackWatcherImpl(track, guid, slot, ...), after SongData::GetGemList: r3 is
// the note chart the new watcher (a player's note tracker) gets, at the track's
// difficulty; r26 the player slot, r28 the track, r29 the SongData. The first
// player on a track plays the song's chart; another gets a copy from a copy of
// the track's GameGemDB (GameGemDB::Duplicate), so their hits don't take the
// first's notes. Copies aren't freed: the design's step 2 gives each player a
// track instead.
void DuplicatePartsNewWatcherHook(PPCRegister& r1, PPCRegister& r13, PPCRegister& r3,
                                  PPCRegister& r26, PPCRegister& r28, PPCRegister& r29) {
    if (!REXCVAR_GET(duplicate_parts) || !r3.u32) return;
    uint8_t* base = GuestBase();
    const uint32_t song_data = r29.u32;
    const uint32_t track = r28.u32;
    const uint32_t slot = r26.u32;
    const uint32_t list = r3.u32;
    {
        std::lock_guard lock(g_gem_mutex);
        auto [it, inserted] = g_track_owner.try_emplace({song_data, track}, slot);
        if (inserted || it->second == slot) return;
    }
    const uint32_t db = Load32(base, Load32(base, song_data + kSongDataGemDBs) + track * 4);
    const uint32_t lists = Load32(base, db);
    const uint32_t lists_end = Load32(base, db + 4);
    int32_t diff = -1;
    for (uint32_t i = 0; lists + i * 4 < lists_end; i++) {
        if (Load32(base, lists + i * 4) == list) diff = static_cast<int32_t>(i);
    }
    if (diff < 0) {
        REXLOG_WARN("duplicate_parts: note chart {:08X} isn't in track {}'s", list, track);
        return;
    }
    PPCContext call = CallContext(r1.u32, r13);
    call.r3.u64 = db;
    GameGemDB__Duplicate(call, base);
    const uint32_t copy = Load32(base, Load32(base, call.r3.u32) + diff * 4);
    call = CallContext(r1.u32, r13);
    call.r3.u64 = copy;
    GameGemList__Reset(call, base);
    REXLOG_INFO("duplicate_parts: player slot {} plays a copy of track {}'s notes", slot, track);
    r3.u64 = copy;
}
