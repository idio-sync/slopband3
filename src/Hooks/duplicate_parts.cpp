#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataNode.h"
#include "src/Game/Symbol.h"
#include "src/Game/guest_layout.h"
#include "src/Hooks/blitz.h"
#include "src/Hooks/duplicate_parts.h"
#include "src/Hooks/head_to_head.h"
#include "src/Hooks/two_lanes.h"
#include "src/Net/online_hooks.h"
#include "src/settings.h"

// Several players on one part (duplicate_parts): two guitarists, two drummers.
// Design: docs/superpowers/specs/2026-11-13-duplicate-parts-design.md. RB3Enhanced
// is prototyping the same on the Wii (its instrument-duplication-new branch).
//
// Joining: any instrument joins any player slot, and a third guitar can join. A
// part someone has (not vocals) stays selectable in Quickplay (songs and
// setlists), outside battles, while the band isn't online. Loading: a second
// player of a part gets a clone of its track, so difficulty, notes, overdrive
// and stars are their own; the clone plays the part's audio stem. A song with
// too many tracks to clone shares the track instead, with a copy of its notes.
// Head to Head's modes (head_to_head.cpp) have all of this whatever the setting
// says, and save nothing either.

namespace {

constexpr uint32_t kTheGameMode = 0x82E02530;       // GameMode*
constexpr uint32_t kTheMetaPerformer = 0x82DFE954;  // MetaPerformer* (MetaPerformer::Current)
constexpr uint32_t kTheNetSession = 0x82CBFAF8;     // NetSession*
// GameMode: mMode (Symbol) +28
constexpr uint32_t kGameModeMode = 28;
// NetSession: mState +104 (3-6 joining or in an online game)
constexpr uint32_t kNetSessionState = 104;
constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
constexpr int kSlots = 4;

uint8_t* GuestBase() { return band3::sdk::Membase(); }

uint32_t Load32(uint8_t* base, uint32_t addr) { return REX_LOAD_U32(addr); }

// parts may be shared: the setting, or a head-to-head mode, whose two players
// are on one part whatever the setting says (head_to_head.cpp)
bool SharingOn() { return REXCVAR_GET(duplicate_parts) || band3::head_to_head::Active(); }

// the band is joining or in an online game: its peers build their own tracks
// and would fail a doubled part's song. A band that can merely be joined online
// (signed in, mOnlineEnabled) still shares parts: a join while a part is shared
// is turned away instead (RefuseOnlineJoin).
bool Online(uint8_t* base) {
    const uint32_t session = Load32(base, kTheNetSession);
    if (!session) return false;
    const int32_t state = static_cast<int32_t>(Load32(base, session + kNetSessionState));
    return state >= 3 && state <= 6;
}

// players may join with any instrument in any slot
bool JoinAllowed(uint8_t* base) { return SharingOn() && !Online(base); }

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
// (in head to head, an empty slot only while the band hasn't its two players)
extern "C" REX_FUNC(OvershellSlot__IsValidControllerType) {
    // nor does anyone join a song played in Blitz, whose player has every part
    if (band3::head_to_head::SlotClosed(ctx, base, ctx.r3.u32) || band3::blitz::Playing(base)) {
        ctx.r3.u64 = 0;
        return;
    }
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

namespace {
constexpr uint32_t kTrackVocals = 3;  // TrackType
// BandUser: mTrackType +16 (BandUser::GetTrackType)
constexpr uint32_t kBandUserTrackType = 16;
}  // namespace

// OvershellPartSelectProvider::IsActive(int), at its loop's bl
// RepresentSamePart(r3 the part's track type, r4 another player's): true skips
// the call with r3 false (not the same part), leaving the part on the list.
// Vocals stay one singer to a part: harmonies already give singers parts of
// their own. IsActive's other RepresentSamePart, career's required part, stays.
bool DuplicatePartsPartTakenHook(PPCRegister& r13, PPCRegister& r3) {
    // r1 from the hooked function's context: rexglue v0.11 passes no r1 to a mid-function
    // hook; it's the hooked function's own context's (the bound one may be band3's, in a call it made)
    const PPCRegister& r1 = band3::sdk::ContextOf(r13).r1;
    if (r3.u32 == kTrackVocals || !ShareAllowed(GuestBase(), r1.u32, r13)) return false;
    r3.u64 = 0;
    return true;
}

// OvershellSlot::ShowChoosePartWait, after its `li r4,11`: a player who picked a
// part goes on to its difficulty (12) instead of waiting for the band's parts to
// settle (11), where two players on one part would be told to pick again. r31
// is the player. Singers wait as before: that's where solo and harmony vocals
// are sorted out.
void DuplicatePartsChooseDiffHook(PPCRegister& r13, PPCRegister& r4,
                                  PPCRegister& r31) {
    // r1 from the hooked function's context: rexglue v0.11 passes no r1 to a mid-function
    // hook; it's the hooked function's own context's (the bound one may be band3's, in a call it made)
    const PPCRegister& r1 = band3::sdk::ContextOf(r13).r1;
    uint8_t* base = GuestBase();
    if (Load32(base, r31.u32 + kBandUserTrackType) == kTrackVocals) return;
    if (ShareAllowed(base, r1.u32, r13)) r4.s64 = 12;
}

// Loading a song --------------------------------------------------------------
//
// SongData::PostLoad gives each player a track: its first call,
// FixUpTrackConfig, has PlayerTrackConfigList::Process hand each player's config
// the first free track of its type (TrackNumOfType). Before that, a player who
// would find none gets a clone of the part's track, appended by the game's own
// SongData::AddTrack: everything the game keeps per track (difficulty, overdrive
// phrases, star thresholds, the gem display) is then that player's own. The
// clone copies the note charts, which a song marks as they're hit; the rest of a
// track's data is only read once loaded (fills, drum maps, rolls, trills, drum
// mixes, phrase lists), so the clone points at the original's. It keeps the
// original's audio track, so both play one stem.

extern "C" void __imp__SongData__PostLoad(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__dt(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PlayerTrackConfigList__TrackNumOfExactType(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemTrackResourceManager__GetFreeSmasherPlate(PPCContext& ctx, uint8_t* base);
REX_EXTERN(SongData__AddTrack);
REX_EXTERN(GameGemList__CopyFrom);
REX_EXTERN(GameGemDB__Duplicate);
REX_EXTERN(GameGemList__Reset);

namespace {
// TrackType
constexpr int32_t kTrackRealGuitar = 6;
constexpr int32_t kTrackRealGuitar22Fret = 7;
constexpr int32_t kTrackRealBass = 8;
constexpr int32_t kTrackRealBass22Fret = 9;
constexpr int32_t kTrackNone = 10;  // and above: pending

// SongData (vectors of one pointer per track; begin, end, capacity)
constexpr uint32_t kSongDataTrackInfos = 0x44;
constexpr uint32_t kSongDataGemDBs = 0xB0;
// the per-track lists a clone shares: fills, drum maps, rolls, trills, pro
// guitar rolls and trills, drum mixes, phrase lists
constexpr uint32_t kSongDataShared[] = {0x5C, 0x68, 0x74, 0x80, 0x8C, 0x98, 0xA4, 0xBC};
// SongData::TrackInfo: name (Symbol) +0, audio type +8, audio track +12, TrackType
// +16, independent slots (bool) +20
constexpr uint32_t kTrackInfoName = 0;
constexpr uint32_t kTrackInfoAudioType = 8;
constexpr uint32_t kTrackInfoAudioTrack = 12;
constexpr uint32_t kTrackInfoType = 16;
constexpr uint32_t kTrackInfoIndependent = 20;
// GameGemDB: vector<GameGemList*> +0, one per difficulty
// PlayerTrackConfigList: mTrackTypes vector<TrackType> (+24 begin, +28 end);
// configs +48 begin, +52 end, 36 bytes each with the TrackType at +16; Process
// hands out tracks only with mNeedsProcessing (+80)
constexpr uint32_t kTrackTypesBegin = 24;
constexpr uint32_t kTrackTypesEnd = 28;
constexpr uint32_t kConfigsBegin = 48;
constexpr uint32_t kConfigsEnd = 52;
constexpr uint32_t kConfigSize = 36;
constexpr uint32_t kConfigType = 16;
constexpr uint32_t kNeedsProcessing = 80;
// overdrive phrases keep their tracks in 16 bits (PhraseAnalyzer::PhraseData)
constexpr size_t kMaxTracks = 16;

// GemTrackResourceManager: vector<SmasherPlateInfo> (+52 begin, +56 end), 20-byte
// entries: plate RndDir* +8, TrackInstrument +12
constexpr uint32_t kPlatesBegin = 52;
constexpr uint32_t kPlatesEnd = 56;
constexpr uint32_t kPlateSize = 20;
constexpr uint32_t kPlateDir = 8;
constexpr uint32_t kPlateInst = 12;
constexpr int32_t kInstPending = -2;

// a clone's own (empty) object in a slot it shares, put back before ~SongData
struct OwnObject {
    uint32_t list;  // SongData offset of the per-track vector
    uint32_t track;
    uint32_t object;
};

std::mutex g_mutex;
// per SongData: the clones' own objects
std::map<uint32_t, std::vector<OwnObject>> g_own_objects;
// past kMaxTracks, players share a track: the first player slot seen on each
// (SongData, track) plays the song's chart, others a copy
std::map<std::pair<uint32_t, uint32_t>, uint32_t> g_track_owner;

// A song with clones: which players' tracks play one audio stem, and how each is
// doing, for MasterAudio's hooks below. By track, as MasterAudio's callbacks are.
struct PartAudio {
    std::vector<uint32_t> source;  // the track it was cloned from, or itself
    std::vector<uint8_t> failing;  // missed since its last hit
    std::vector<uint8_t> left;     // its player left the song
};
// per SongData
std::map<uint32_t, PartAudio> g_part_audio;

// the song loaded last has players sharing a part
std::atomic<bool> g_shared_part{false};

// element i of the pointer vector at object + list
uint32_t VectorAt(uint8_t* base, uint32_t object, uint32_t list, uint32_t i) {
    return Load32(base, Load32(base, object + list) + i * 4);
}

// the first track of `type` that isn't taken, or -1
int32_t FreeTrack(const std::vector<int32_t>& types, const std::vector<bool>& taken, int32_t type) {
    for (size_t i = 0; i < types.size(); i++) {
        if (types[i] == type && !taken[i]) return static_cast<int32_t>(i);
    }
    return -1;
}

// the first track of `type`, or -1
int32_t FirstTrack(const std::vector<int32_t>& types, int32_t type) {
    for (size_t i = 0; i < types.size(); i++) {
        if (types[i] == type) return static_cast<int32_t>(i);
    }
    return -1;
}

// TrackNumOfType: without a track of their own type, 22-fret pro guitar and
// bass take the 17-fret one (the game charts one)
int32_t FallbackType(int32_t type) {
    if (type == kTrackRealGuitar22Fret) return kTrackRealGuitar;
    if (type == kTrackRealBass22Fret) return kTrackRealBass;
    return -1;
}

// appends a clone of track `source`; returns its index
uint32_t CloneTrack(PPCContext& ctx, uint8_t* base, uint32_t song_data, uint32_t source,
                    std::vector<OwnObject>& own) {
    const uint32_t info = VectorAt(base, song_data, kSongDataTrackInfos, source);
    const uint32_t index = (Load32(base, song_data + kSongDataTrackInfos + 4) -
                            Load32(base, song_data + kSongDataTrackInfos)) / 4;
    PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
    call.r3.u64 = song_data;
    call.r4.s64 = -1;  // AddTrack appends whatever this says
    call.r5.u64 = Load32(base, info + kTrackInfoAudioTrack);
    call.r6.u64 = Load32(base, info + kTrackInfoName);
    call.r7.u64 = Load32(base, info + kTrackInfoAudioType);
    call.r8.u64 = Load32(base, info + kTrackInfoType);
    call.r9.u64 = REX_LOAD_U8(info + kTrackInfoIndependent);
    SongData__AddTrack(call, base);

    // each difficulty's notes, as GameGemDB::Duplicate copies them
    const uint32_t from = VectorAt(base, song_data, kSongDataGemDBs, source);
    const uint32_t to = VectorAt(base, song_data, kSongDataGemDBs, index);
    const uint32_t lists = (Load32(base, from + 4) - Load32(base, from)) / 4;
    for (uint32_t d = 0; d < lists; d++) {
        call = CallContext(ctx.r1.u32, ctx.r13);
        call.r3.u64 = VectorAt(base, to, 0, d);
        call.r4.u64 = VectorAt(base, from, 0, d);
        GameGemList__CopyFrom(call, base);
    }
    for (const uint32_t list : kSongDataShared) {
        const uint32_t slot = Load32(base, song_data + list) + index * 4;
        own.push_back({list, index, Load32(base, slot)});
        REX_STORE_U32(slot, VectorAt(base, song_data, list, source));
    }
    band3::two_lanes::OnTrackCloned(base, song_data, source, index);
    return index;
}

// Replays PlayerTrackConfigList::Process' handing out of tracks (configs in
// order, TrackNumOfType) and clones a track for each player it would leave
// without one. Vocals aren't shared (the lobby keeps one singer to a part).
void CloneTracksForPlayers(PPCContext& ctx, uint8_t* base) {
    const uint32_t song_data = ctx.r3.u32;
    const uint32_t configs = ctx.r4.u32;
    if (!configs || !REX_LOAD_U8(configs + kNeedsProcessing)) return;

    std::vector<int32_t> types;
    const uint32_t infos_end = Load32(base, song_data + kSongDataTrackInfos + 4);
    for (uint32_t i = Load32(base, song_data + kSongDataTrackInfos); i < infos_end; i += 4) {
        types.push_back(static_cast<int32_t>(Load32(base, Load32(base, i) + kTrackInfoType)));
    }
    std::vector<bool> taken(types.size(), false);
    std::vector<OwnObject> own;
    PartAudio audio;
    for (uint32_t i = 0; i < types.size(); i++) audio.source.push_back(i);

    const uint32_t end = Load32(base, configs + kConfigsEnd);
    for (uint32_t c = Load32(base, configs + kConfigsBegin); c < end; c += kConfigSize) {
        const int32_t type = static_cast<int32_t>(Load32(base, c + kConfigType));
        if (type < 0 || type >= kTrackNone || type == static_cast<int32_t>(kTrackVocals)) continue;
        const int32_t fallback = FallbackType(type);
        int32_t track = FreeTrack(types, taken, type);
        if (track < 0 && fallback >= 0) track = FreeTrack(types, taken, fallback);
        if (track >= 0) {
            taken[track] = true;
            continue;
        }
        // every track of the part is taken: clone the part's first
        int32_t source = FirstTrack(types, type);
        if (source < 0 && fallback >= 0) source = FirstTrack(types, fallback);
        if (source < 0) continue;  // the song hasn't the part
        if (types.size() >= kMaxTracks) {
            REXLOG_WARN("duplicate_parts: the song has {} tracks, so a player shares track {} "
                        "(its overdrive, stars and difficulty follow the track's first player)",
                        types.size(), source);
            g_shared_part = true;
            continue;
        }
        const uint32_t clone = CloneTrack(ctx, base, song_data, source, own);
        types.push_back(types[source]);
        taken.push_back(true);
        audio.source.push_back(static_cast<uint32_t>(source));
        g_shared_part = true;
        REXLOG_INFO("duplicate_parts: track {} is a clone of track {} (type {})", clone, source,
                    types[source]);
    }
    if (!own.empty()) {
        audio.failing.assign(audio.source.size(), 0);
        audio.left.assign(audio.source.size(), 0);
        std::lock_guard lock(g_mutex);
        g_own_objects[song_data] = std::move(own);
        g_part_audio[song_data] = std::move(audio);
    }
}
}  // namespace

// SongData::PostLoad(PlayerTrackConfigList*): every MIDI file is read, and no
// track is handed out yet
extern "C" REX_FUNC(SongData__PostLoad) {
    g_shared_part = false;
    band3::two_lanes::ForgetSong();
    if (SharingOn()) CloneTracksForPlayers(ctx, base);
    __imp__SongData__PostLoad(ctx, base);
}

// SongData::~SongData deletes each track's objects: the clones' shared slots get
// their own objects back first, so each object is deleted once
extern "C" REX_FUNC(SongData__dt) {
    const uint32_t song_data = ctx.r3.u32;
    {
        std::lock_guard lock(g_mutex);
        if (const auto it = g_own_objects.find(song_data); it != g_own_objects.end()) {
            for (const OwnObject& o : it->second) {
                REX_STORE_U32(Load32(base, song_data + o.list) + o.track * 4, o.object);
            }
            g_own_objects.erase(it);
        }
        std::erase_if(g_track_owner, [&](const auto& e) { return e.first.first == song_data; });
        g_part_audio.erase(song_data);
    }
    __imp__SongData__dt(ctx, base);
}

// PlayerTrackConfigList::TrackNumOfExactType(TrackType): past kMaxTracks, where
// no track was cloned, the type's first track, shared, instead of -1 (which
// fails the song's load: "Couldn't create track of type")
extern "C" REX_FUNC(PlayerTrackConfigList__TrackNumOfExactType) {
    const uint32_t list = ctx.r3.u32;
    const int32_t type = ctx.r4.s32;
    __imp__PlayerTrackConfigList__TrackNumOfExactType(ctx, base);
    if (!SharingOn() || ctx.r3.s32 != -1 ||
        type == static_cast<int32_t>(kTrackVocals)) {
        return;
    }
    const uint32_t begin = Load32(base, list + kTrackTypesBegin);
    const uint32_t end = Load32(base, list + kTrackTypesEnd);
    for (uint32_t i = 0; begin + i * 4 < end; i++) {
        if (static_cast<int32_t>(Load32(base, begin + i * 4)) == type) {
            ctx.r3.s64 = i;
            return;
        }
    }
}

// Joining mid-song (prototype) ------------------------------------------------
//
// A player who joins a song in progress is given a track by Game::AddPlayer:
// PlayerTrackConfigList::ProcessConfig (by user guid) hands their new config the
// first free track of its type, then SongData::UpdatePlayerTrackConfigList sets
// each track's difficulty. Tracks are cloned at load only, so a part someone
// already plays had none free, and the joiner was put on the first player's own
// track: one track's difficulty, overdrive and stars for both, the difficulty
// picked last, so the first player's notes no longer matched their inputs.
//
// So before the track is handed out, a joiner who'd find none free gets a clone
// of the part's first track, made as at load (CloneTrack), its notes reset for
// a player starting now; the config list gets the track (its type, not taken).
// Once ProcessConfig has handed it out, SongData::SetUpTrackDifficulties gives
// it the joiner's difficulty, and PostLoadTrack registers it as PostLoad does
// each track (the beat matchers, its phrases), which reads that difficulty.

extern "C" void __imp__PlayerTrackConfigList__ProcessConfig_8276FB98(PPCContext& ctx,
                                                                     uint8_t* base);
REX_EXTERN(PlayerTrackConfigList__GetConfigByUserGuid);
REX_EXTERN(SongData__PostLoadTrack);
REX_EXTERN(SongData__SetUpTrackDifficulties);
// vector<4-byte>::push_back(const T&)
REX_EXTERN(stlpmtx_std__vector_ChatReceiver_Ptr_stlpmtx_std_StlNodeAlloc_ChatReceiver_Ptr__push_back);

namespace {
constexpr uint32_t kTheSongDBJoin = 0x82E023F8;  // SongDB*: its SongData* +4
constexpr uint32_t kSongDBSongDataJoin = 4;
// PlayerTrackConfigList's per-track vectors (begin, end, capacity), Process
// makes one entry each per track: +0 and +12 (0 until handed out), the track
// types +24, taken (int) +36
constexpr uint32_t kConfigListPerTrack[] = {0, 12, kTrackTypesBegin, 36};
constexpr uint32_t kTrackTaken = 36;
// GameGemDB's lists
constexpr uint32_t kGemDBLists = 0;

// the first track of `type` (or its fallback) in `list` not taken, or -1
int32_t FreeConfigTrack(uint8_t* base, uint32_t list, int32_t type) {
    const uint32_t begin = Load32(base, list + kTrackTypesBegin);
    const uint32_t count = (Load32(base, list + kTrackTypesEnd) - begin) / 4;
    const uint32_t taken = Load32(base, list + kTrackTaken);
    for (const int32_t t : {type, FallbackType(type)}) {
        if (t < 0) continue;
        for (uint32_t i = 0; i < count; i++) {
            if (static_cast<int32_t>(Load32(base, begin + i * 4)) == t &&
                !Load32(base, taken + i * 4)) {
                return static_cast<int32_t>(i);
            }
        }
    }
    return -1;
}

void PushBack(PPCContext& ctx, uint8_t* base, uint32_t vector, uint32_t value) {
    const uint32_t node = ctx.r1.u32 - 0x300;
    REX_STORE_U32(node, value);
    PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
    call.r3.u64 = vector;
    call.r4.u64 = node;
    stlpmtx_std__vector_ChatReceiver_Ptr_stlpmtx_std_StlNodeAlloc_ChatReceiver_Ptr__push_back(call,
                                                                                            base);
}

// gives the joining player whose config is `list`'s for `guid` a clone of their
// part's track when none is free; false when it doesn't
bool CloneTrackForJoiner(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t guid) {
    PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
    call.r3.u64 = list;
    call.r4.u64 = guid;
    PlayerTrackConfigList__GetConfigByUserGuid(call, base);
    const uint32_t config = call.r3.u32;
    if (!config) return false;
    const int32_t type = static_cast<int32_t>(Load32(base, config + kConfigType));
    if (type < 0 || type >= kTrackNone || type == static_cast<int32_t>(kTrackVocals)) return false;
    if (FreeConfigTrack(base, list, type) >= 0) return false;  // as the game would

    const uint32_t song_db = Load32(base, kTheSongDBJoin);
    const uint32_t song_data = song_db ? Load32(base, song_db + kSongDBSongDataJoin) : 0;
    if (!song_data) return false;
    std::vector<int32_t> types;
    const uint32_t infos_end = Load32(base, song_data + kSongDataTrackInfos + 4);
    for (uint32_t i = Load32(base, song_data + kSongDataTrackInfos); i < infos_end; i += 4) {
        types.push_back(static_cast<int32_t>(Load32(base, Load32(base, i) + kTrackInfoType)));
    }
    const uint32_t list_tracks =
        (Load32(base, list + kTrackTypesEnd) - Load32(base, list + kTrackTypesBegin)) / 4;
    if (list_tracks != types.size()) {
        REXLOG_WARN("duplicate_parts: a player joining mid-song: the song has {} tracks, its "
                    "players' list {}; no clone",
                    types.size(), list_tracks);
        return false;
    }
    int32_t source = FirstTrack(types, type);
    if (source < 0 && FallbackType(type) >= 0) source = FirstTrack(types, FallbackType(type));
    if (source < 0) return false;
    if (types.size() >= kMaxTracks) {
        REXLOG_WARN("duplicate_parts: the song has {} tracks, so a player joining mid-song "
                    "shares track {}",
                    types.size(), source);
        return false;
    }

    std::vector<OwnObject> own;
    const uint32_t clone = CloneTrack(ctx, base, song_data, source, own);
    // the clone's notes start unplayed, as a joiner's own track's would be
    const uint32_t db = VectorAt(base, song_data, kSongDataGemDBs, clone);
    const uint32_t lists = (Load32(base, db + kGemDBLists + 4) - Load32(base, db + kGemDBLists)) / 4;
    for (uint32_t d = 0; d < lists; d++) {
        call = CallContext(ctx.r1.u32, ctx.r13);
        call.r3.u64 = VectorAt(base, db, kGemDBLists, d);
        GameGemList__Reset(call, base);
    }
    for (const uint32_t vector : kConfigListPerTrack) {
        PushBack(ctx, base, list + vector,
                 vector == kTrackTypesBegin ? static_cast<uint32_t>(types[source]) : 0);
    }

    {
        std::lock_guard lock(g_mutex);
        auto& objects = g_own_objects[song_data];
        objects.insert(objects.end(), own.begin(), own.end());
        PartAudio& audio = g_part_audio[song_data];
        while (audio.source.size() < clone) {
            audio.source.push_back(static_cast<uint32_t>(audio.source.size()));
        }
        audio.source.push_back(static_cast<uint32_t>(source));
        audio.failing.resize(audio.source.size(), 0);
        audio.left.resize(audio.source.size(), 0);
    }
    g_shared_part = true;
    REXLOG_INFO("duplicate_parts: a player joining mid-song plays track {}, a clone of track {} "
                "(type {})",
                clone, source, types[source]);
    return true;
}

// PhraseAnalyzer (SongData +200): its overdrive phrases (PhraseData, 8 bytes:
// tracks mask (16 bits) +2) +8 begin, +12 end; its raw phrases (24 bytes: track
// +0, start tick +8, phrase id +20, -1 until Analyze) +20 begin, +24 end
constexpr uint32_t kSongDataAnalyzer = 200;
constexpr uint32_t kAnalyzerPhrasesBegin = 8;
constexpr uint32_t kPhraseDataSize = 8;
constexpr uint32_t kPhraseDataTracks = 2;
constexpr uint32_t kAnalyzerRawBegin = 20;
constexpr uint32_t kRawSize = 24;
constexpr uint32_t kRawTrack = 0;
constexpr uint32_t kRawStart = 8;
constexpr uint32_t kRawId = 20;

// PhraseAnalyzer::Analyze ran at load, before the clone: PostLoadTrack added
// the clone's raw phrases unnumbered. Running Analyze again would number every
// phrase afresh under the players already playing them, so the clone's phrases
// are given what Analyze gives a clone at load: its source's phrase at the same
// tick, and a place in each of those phrases' tracks.
void JoinPhrases(uint8_t* base, uint32_t song_data, uint32_t clone) {
    const uint32_t analyzer = Load32(base, song_data + kSongDataAnalyzer);
    if (!analyzer) return;
    uint32_t source = clone;
    {
        std::lock_guard lock(g_mutex);
        if (const auto it = g_part_audio.find(song_data);
            it != g_part_audio.end() && clone < it->second.source.size()) {
            source = it->second.source[clone];
        }
    }
    if (source == clone) return;
    const uint32_t raw_begin = Load32(base, analyzer + kAnalyzerRawBegin);
    const uint32_t raw_end = Load32(base, analyzer + kAnalyzerRawBegin + 4);
    int numbered = 0;
    int unnumbered = 0;
    for (uint32_t r = raw_begin; r < raw_end; r += kRawSize) {
        if (Load32(base, r + kRawTrack) != clone ||
            static_cast<int32_t>(Load32(base, r + kRawId)) != -1) {
            continue;
        }
        const uint32_t start = Load32(base, r + kRawStart);
        bool found = false;
        for (uint32_t s = raw_begin; s < raw_end; s += kRawSize) {
            if (Load32(base, s + kRawTrack) == source && Load32(base, s + kRawStart) == start) {
                REX_STORE_U32(r + kRawId, Load32(base, s + kRawId));
                found = true;
                break;
            }
        }
        found ? numbered++ : unnumbered++;
    }
    const uint16_t source_bit = static_cast<uint16_t>(1u << source);
    const uint16_t clone_bit = static_cast<uint16_t>(1u << clone);
    int phrases = 0;
    const uint32_t end = Load32(base, analyzer + kAnalyzerPhrasesBegin + 4);
    for (uint32_t p = Load32(base, analyzer + kAnalyzerPhrasesBegin); p < end; p += kPhraseDataSize) {
        const uint16_t tracks = REX_LOAD_U16(p + kPhraseDataTracks);
        if (!(tracks & source_bit)) continue;
        REX_STORE_U16(p + kPhraseDataTracks, tracks | clone_bit);
        phrases++;
    }
    REXLOG_INFO("duplicate_parts: track {} joins {} overdrive phrases of track {} ({} raw phrases "
                "numbered, {} without a match)",
                clone, phrases, source, numbered, unnumbered);
}

// once the joiner has the clone (and the list its difficulty): the tracks'
// difficulties, then the clone registered as PostLoad registers each track
void RegisterClone(PPCContext& ctx, uint8_t* base, uint32_t list) {
    const uint32_t song_data = Load32(base, Load32(base, kTheSongDBJoin) + kSongDBSongDataJoin);
    const uint32_t clone = (Load32(base, song_data + kSongDataTrackInfos + 4) -
                            Load32(base, song_data + kSongDataTrackInfos)) / 4 - 1;
    PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
    call.r3.u64 = song_data;
    call.r4.u64 = list;
    SongData__SetUpTrackDifficulties(call, base);
    call = CallContext(ctx.r1.u32, ctx.r13);
    call.r3.u64 = song_data;
    call.r4.u64 = clone;
    SongData__PostLoadTrack(call, base);
    JoinPhrases(base, song_data, clone);
}
}  // namespace

// PlayerTrackConfigList::ProcessConfig(const UserGuid&), from Game::AddPlayer:
// a player joining a song in progress gets their track
extern "C" REX_FUNC(PlayerTrackConfigList__ProcessConfig_8276FB98) {
    const uint32_t list = ctx.r3.u32;
    const bool cloned = SharingOn() && CloneTrackForJoiner(ctx, base, list, ctx.r4.u32);
    __imp__PlayerTrackConfigList__ProcessConfig_8276FB98(ctx, base);
    if (cloned) RegisterClone(ctx, base, list);
    band3::two_lanes::OnPlayerJoined(ctx, base);
}

// The strikeline (smasher plate): GemTrackResourceManager's pool has one per
// instrument (InitSmasherPlates), each its own .milo, and a track takes one
// (GemTrackDir::SetupSmasherPlate) for its frets' smash and flame animations. A
// second track of an instrument found none free. Sharing the first's lit both
// tracks' frets for either player's presses, so the pool gets another plate:
// a fresh load of the same file, set up as InitSmasherPlates sets up its own and
// handed back to the pool on release like them, for the next song to reuse.

REX_EXTERN(FilePath__ct);
REX_EXTERN(FilePath__sdtor);
REX_EXTERN(DirLoader__LoadObjects);
REX_EXTERN(Hmx__Object__HandleType);
REX_EXTERN(DataArray__Release);
// ObjPtr<RndDir>::operator=(RndDir*), its destructor, and the pool's push_back
REX_EXTERN(ObjPtr_EventTrigger_ObjectDir_as);
REX_EXTERN(ObjPtr_RndDir__ObjPtr_RndDir_8229E258);
REX_EXTERN(stlpmtx_std__vector_GemTrackResourceManager_SmasherPlateInfo_stlpmtx_std_StlNodeAlloc_GemTrackResourceManager_SmasherPla_82356980);

namespace {
// ObjectDir: the .milo it was loaded from (const char*) +100
constexpr uint32_t kObjectDirPathName = 100;
// SmasherPlateInfo: ObjPtr<RndDir> (vtable +0, owner +4, plate +8), in use (bool) +16
constexpr uint32_t kPlateInUse = 16;
// InitSmasherPlates' static Message setup_draworder (its DataArray +4) and the
// guard bit that says it's built
constexpr uint32_t kSetupDrawOrder = 0x82CBE77C;
constexpr uint32_t kSetupDrawOrderGuard = 0x82CBE778;
// a DataNode's type (+4) flag for a DataArray it holds a reference on
constexpr uint32_t kDataNodeArrayFlag = 0x10;

// Loads another copy of `plate`'s .milo, adds it to the pool `mgr` (vector at
// +52) as `inst`'s and in use, and returns it; 0 when it can't
uint32_t LoadExtraPlate(PPCContext& ctx, uint8_t* base, uint32_t mgr, uint32_t entry, int32_t inst) {
    const uint32_t plate = Load32(base, entry + kPlateDir);
    const uint32_t path = plate ? Load32(base, plate + kObjectDirPathName) : 0;
    const char* text = path ? rex::memory::GuestPtr<const char*>(base, path) : nullptr;
    if (!text || !*text) return 0;
    const std::string file = text;  // copied: the stack below holds the guest's copy

    // the stack below the hooked frame: the path's text, its FilePath, a
    // SmasherPlateInfo, a DataNode, and the calls' frames below them
    const uint32_t top = ctx.r1.u32;
    const uint32_t text_at = top - 0x200;
    const uint32_t file_path = top - 0x220;
    const uint32_t info = top - 0x240;
    const uint32_t node = top - 0x250;
    std::memcpy(base + text_at, file.c_str(), file.size() + 1);
    auto call_context = [&] {
        PPCContext call{};
        call.r1.u64 = top - 0x400;
        call.r13 = ctx.r13;
        return call;
    };

    PPCContext call = call_context();
    call.r3.u64 = file_path;
    call.r4.u64 = text_at;
    FilePath__ct(call, base);
    call = call_context();
    call.r3.u64 = file_path;
    call.r4.u64 = 0;  // no callback: loaded now
    call.r5.u64 = 0;
    DirLoader__LoadObjects(call, base);
    const uint32_t copy = call.r3.u32;
    call = call_context();
    call.r3.u64 = file_path;
    call.r4.u64 = 0;  // destroy, don't free
    FilePath__sdtor(call, base);
    if (!copy) {
        REXLOG_WARN("duplicate_parts: {} didn't load, so a second track shares its strikeline", file);
        return 0;
    }

    // a SmasherPlateInfo as InitSmasherPlates builds one, copied into the pool
    REX_STORE_U32(info, Load32(base, entry));          // ObjPtr's vtable
    REX_STORE_U32(info + 4, Load32(base, entry + 4));  // its owner, the pool
    REX_STORE_U32(info + kPlateDir, 0);
    call = call_context();
    call.r3.u64 = info;
    call.r4.u64 = copy;
    ObjPtr_EventTrigger_ObjectDir_as(call, base);
    REX_STORE_U32(info + kPlateInst, static_cast<uint32_t>(inst));
    REX_STORE_U8(info + kPlateInUse, 1);
    call = call_context();
    call.r3.u64 = mgr + kPlatesBegin;
    call.r4.u64 = info;
    stlpmtx_std__vector_GemTrackResourceManager_SmasherPlateInfo_stlpmtx_std_StlNodeAlloc_GemTrackResourceManager_SmasherPla_82356980(call, base);
    call = call_context();
    call.r3.u64 = info;
    ObjPtr_RndDir__ObjPtr_RndDir_8229E258(call, base);

    // setup_draworder, as InitSmasherPlates sends each of its plates: to the
    // plate's Hmx::Object, its virtual base
    if (Load32(base, kSetupDrawOrderGuard) & 1) {
        call = call_context();
        call.r3.u64 = node;
        call.r4.u64 = copy + Load32(base, Load32(base, copy + 4) + 4) + 4;
        call.r5.u64 = Load32(base, kSetupDrawOrder + 4);
        Hmx__Object__HandleType(call, base);
        if (Load32(base, node + 4) & kDataNodeArrayFlag) {
            call = call_context();
            call.r3.u64 = Load32(base, node);
            DataArray__Release(call, base);
        }
    }
    REXLOG_INFO("duplicate_parts: another strikeline from {} for a second track", file);
    return copy;
}
}  // namespace

// GemTrackResourceManager::GetFreeSmasherPlate(TrackInstrument): a free plate
// for the instrument, or another loaded into the pool; failing that, the
// instrument's first, shared
extern "C" REX_FUNC(GemTrackResourceManager__GetFreeSmasherPlate) {
    const uint32_t mgr = ctx.r3.u32;
    const int32_t inst = ctx.r4.s32;
    PPCContext saved = ctx;
    __imp__GemTrackResourceManager__GetFreeSmasherPlate(ctx, base);
    if (!SharingOn() || ctx.r3.u32 != 0 || inst == kInstPending) return;
    const uint32_t end = Load32(base, mgr + kPlatesEnd);
    for (uint32_t e = Load32(base, mgr + kPlatesBegin); e < end; e += kPlateSize) {
        if (static_cast<int32_t>(Load32(base, e + kPlateInst)) != inst) continue;
        const uint32_t shared = Load32(base, e + kPlateDir);
        const uint32_t extra = LoadExtraPlate(saved, base, mgr, e, inst);
        ctx.r3.u64 = extra ? extra : shared;
        return;
    }
}

// NewTrackWatcherImpl(track, guid, slot, ...), after SongData::GetGemList: r3 is
// the note chart the new watcher (a player's note tracker) gets; r26 the player
// slot, r28 the track, r29 the SongData. On a shared track (past kMaxTracks) the
// first player plays the song's chart and another a copy from a copy of the
// track's GameGemDB (GameGemDB::Duplicate), so their hits don't take the
// first's notes. Those copies aren't freed: the watchers holding them may
// outlive the SongData. (A Tug of War on such a track keeps both charts whole:
// head_to_head.cpp.)
void DuplicatePartsNewWatcherHook(PPCRegister& r13, PPCRegister& r3,
                                  PPCRegister& r26, PPCRegister& r28, PPCRegister& r29) {
    // r1 from the hooked function's context: rexglue v0.11 passes no r1 to a mid-function
    // hook; it's the hooked function's own context's (the bound one may be band3's, in a call it made)
    const PPCRegister& r1 = band3::sdk::ContextOf(r13).r1;
    if (!SharingOn() || !r3.u32) return;
    uint8_t* base = GuestBase();
    const uint32_t song_data = r29.u32;
    const uint32_t track = r28.u32;
    const uint32_t slot = r26.u32;
    const uint32_t list = r3.u32;
    {
        std::lock_guard lock(g_mutex);
        auto [it, inserted] = g_track_owner.try_emplace({song_data, track}, slot);
        if (inserted || it->second == slot) return;
    }
    const uint32_t db = VectorAt(base, song_data, kSongDataGemDBs, track);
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
    const uint32_t copy = VectorAt(base, call.r3.u32, 0, diff);
    call = CallContext(r1.u32, r13);
    call.r3.u64 = copy;
    GameGemList__Reset(call, base);
    REXLOG_INFO("duplicate_parts: player slot {} plays a copy of shared track {}'s notes", slot,
                track);
    r3.u64 = copy;
}

// The part's audio ---------------------------------------------------------------
//
// A clone plays its part's audio stem, so MasterAudio hears two players on one
// stem: each one's hits unmute it and misses mute it, and its owner (whose
// whammy bends the pitch, whose Ignore counts) is whoever set the track last.
// Its callbacks take the player's track, the clone's or the original's, so the
// hooks below tell the players apart: a miss mutes the stem only while nobody
// else on it is succeeding, the part's first player owns it, and a player
// failing out or leaving doesn't mute or reset a stem another still plays.

extern "C" void __imp__MasterAudio__Hit(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__Miss(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__Pass(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__ReleaseGem(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__SetTrack(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__MuteTrack_8277EB70(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__ResetTrack_8277F918(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__SetFX_8277E928(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__Jump(PPCContext& ctx, uint8_t* base);

namespace {
using band3::guest::kMasterAudioSongData;

// the MasterAudio of a hook called on its BeatMasterSink
uint32_t SinkAudio(uint32_t sink) { return sink - band3::guest::kMasterAudioSink; }

// the song's PartAudio, when it has clones and `track` is one of its tracks
PartAudio* FindPartAudio(uint8_t* base, uint32_t audio, int32_t track) {
    const auto it = g_part_audio.find(Load32(base, audio + kMasterAudioSongData));
    if (it == g_part_audio.end() || track < 0 ||
        static_cast<size_t>(track) >= it->second.source.size()) {
        return nullptr;
    }
    return &it->second;
}

// another player on track's stem who hasn't left (and, with `succeeding`, isn't
// missing). In a Tug of War nobody else is succeeding: the stem is the turn's
// player's, and the other has no notes to miss until their turn.
bool OtherPlayer(const PartAudio& a, int32_t track, bool succeeding) {
    if (succeeding && band3::head_to_head::TakingTurns()) return false;
    for (size_t i = 0; i < a.source.size(); i++) {
        if (static_cast<int32_t>(i) != track && a.source[i] == a.source[track] && !a.left[i] &&
            (!succeeding || !a.failing[i])) {
            return true;
        }
    }
    return false;
}

// a player on `track` missed: true keeps the stem playing for another who isn't
bool KeepPlaying(uint8_t* base, uint32_t audio, int32_t track) {
    std::lock_guard lock(g_mutex);
    PartAudio* a = FindPartAudio(base, audio, track);
    if (!a) return false;
    a->failing[track] = 1;
    return OtherPlayer(*a, track, true);
}

// `track` is a clone: the part's first player owns the stem
bool IsClone(uint8_t* base, uint32_t audio, int32_t track) {
    std::lock_guard lock(g_mutex);
    const PartAudio* a = FindPartAudio(base, audio, track);
    return a && a->source[track] != static_cast<uint32_t>(track);
}
}  // namespace

// MasterAudio::Hit(track, ms, gem, ...): the player is succeeding
extern "C" REX_FUNC(MasterAudio__Hit) {
    {
        std::lock_guard lock(g_mutex);
        if (PartAudio* a = FindPartAudio(base, SinkAudio(ctx.r3.u32), ctx.r4.s32)) {
            a->failing[ctx.r4.s32] = 0;
        }
    }
    __imp__MasterAudio__Hit(ctx, base);
}

// MasterAudio::Miss(track, ...): mutes the stem
extern "C" REX_FUNC(MasterAudio__Miss) {
    if (KeepPlaying(base, SinkAudio(ctx.r3.u32), ctx.r4.s32)) return;
    __imp__MasterAudio__Miss(ctx, base);
}

// MasterAudio::Pass(track, ms, gem, missed): a note let by mutes the stem
extern "C" REX_FUNC(MasterAudio__Pass) {
    if (ctx.r6.u32 & 0xFF && KeepPlaying(base, SinkAudio(ctx.r3.u32), ctx.r4.s32)) return;
    __imp__MasterAudio__Pass(ctx, base);
}

// MasterAudio::ReleaseGem(track, ...): a sustain let go early mutes the stem
// (when it's the stem's last played note)
extern "C" REX_FUNC(MasterAudio__ReleaseGem) {
    {
        std::lock_guard lock(g_mutex);
        const PartAudio* a = FindPartAudio(base, SinkAudio(ctx.r3.u32), ctx.r4.s32);
        if (a && OtherPlayer(*a, ctx.r4.s32, true)) return;
    }
    __imp__MasterAudio__ReleaseGem(ctx, base);
}

// MasterAudio::SetTrack(const UserGuid&, track): makes the player the stem's owner
extern "C" REX_FUNC(MasterAudio__SetTrack) {
    const uint32_t audio = SinkAudio(ctx.r3.u32);
    if (IsClone(base, audio, ctx.r5.s32)) return;
    band3::blitz::OnStem(base, audio, ctx.r4.u32, ctx.r5.s32);
    __imp__MasterAudio__SetTrack(ctx, base);
}

// MasterAudio::SetFX(track, core, on): GemPlayer::SetReverb, the overdrive
// reverb; a stem has one, the first player's
extern "C" REX_FUNC(MasterAudio__SetFX_8277E928) {
    if (IsClone(base, ctx.r3.u32, ctx.r4.s32)) return;
    band3::blitz::OnReverb(ctx.r4.s32, ctx.r6.u32 & 0xFF);
    __imp__MasterAudio__SetFX_8277E928(ctx, base);
}

// MasterAudio::MuteTrack(track), from BeatMatcher::Enable(false): the player
// failed out
extern "C" REX_FUNC(MasterAudio__MuteTrack_8277EB70) {
    if (KeepPlaying(base, ctx.r3.u32, ctx.r4.s32)) return;
    __imp__MasterAudio__MuteTrack_8277EB70(ctx, base);
}

// MasterAudio::ResetTrack(track, joined), from Leave (false) and a player
// joining mid-song (true): a player leaving makes the stem background audio
extern "C" REX_FUNC(MasterAudio__ResetTrack_8277F918) {
    {
        std::lock_guard lock(g_mutex);
        if (PartAudio* a = FindPartAudio(base, ctx.r3.u32, ctx.r4.s32)) {
            const bool joined = ctx.r5.u32 & 0xFF;
            a->left[ctx.r4.s32] = !joined;
            if (!joined && OtherPlayer(*a, ctx.r4.s32, false)) return;
        }
    }
    __imp__MasterAudio__ResetTrack_8277F918(ctx, base);
}

// MasterAudio::Jump(ms): a restart or seek resets every stem; so are the players
extern "C" REX_FUNC(MasterAudio__Jump) {
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_part_audio.find(Load32(base, ctx.r3.u32 + kMasterAudioSongData));
        if (it != g_part_audio.end()) {
            std::fill(it->second.failing.begin(), it->second.failing.end(), 0);
        }
    }
    __imp__MasterAudio__Jump(ctx, base);
}

// Saves ---------------------------------------------------------------------------
//
// A song where players shared a part saves nothing to the profile or online: its
// band score and stars aren't comparable to a band's like any other's. Nor does
// a head-to-head song, whatever its tracks: it isn't a band's at all; nor one with
// a player on two lanes (two_lanes.cpp), whose chart is an easier one. The
// results screen still shows it, and band3's score history keeps its runs,
// marked. MetaPerformer::TriggerSongCompletion and CompleteSong run as ever (tour
// reads their gig data, score history hooks them); what they'd write is skipped.

bool band3::duplicate_parts::SongHasSharedPart() { return g_shared_part; }

namespace {
// the song saves nothing: a shared part, head to head, or a player on two lanes
bool SavesBlocked() {
    return g_shared_part || band3::head_to_head::Active() || band3::two_lanes::SongHasTwoLanes();
}
}  // namespace

bool band3::duplicate_parts::BandOnline() { return Online(GuestBase()); }

REX_EXTERN(BandUserMgr__GetUserFromSlot);

bool band3::duplicate_parts::RefuseOnlineJoin(PPCContext& ctx, uint8_t* base) {
    if (band3::head_to_head::Active()) return true;
    if (!REXCVAR_GET(duplicate_parts)) return false;
    const uint32_t mgr = Load32(base, kTheBandUserMgr);
    if (!mgr) return false;
    std::vector<uint32_t> parts;
    for (int slot = 0; slot < kSlots; slot++) {
        PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
        call.r3.u64 = mgr;
        call.r4.u64 = static_cast<uint32_t>(slot);
        BandUserMgr__GetUserFromSlot(call, base);
        const uint32_t user = call.r3.u32;
        if (!user) continue;
        const uint32_t type = Load32(base, user + kBandUserTrackType);
        if (type == kTrackVocals || type >= static_cast<uint32_t>(kTrackNone)) continue;
        if (std::find(parts.begin(), parts.end(), type) != parts.end()) return true;
        parts.push_back(type);
    }
    return false;
}

extern "C" void __imp__MetaPerformer__CanUpdateScoreLeaderboards(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandProfile__UpdatePerformanceData(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__AccomplishmentManager__HandlePreSongCompleted(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__AccomplishmentManager__HandleSongCompleted(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__AccomplishmentManager__HandleSetlistCompleted(PPCContext& ctx, uint8_t* base);

// MetaPerformer::CanUpdateScoreLeaderboards: false keeps
// PotentiallyUpdateLeaderboards from SaveAndUploadScores, the song's band and
// part scores in the profile and their upload (RecordScore)
extern "C" REX_FUNC(MetaPerformer__CanUpdateScoreLeaderboards) {
    if (SavesBlocked()) {
        REXLOG_INFO("duplicate_parts: a song with a shared part, a player on two lanes or head to "
                    "head saves no scores");
        ctx.r3.u64 = 0;
        return;
    }
    __imp__MetaPerformer__CanUpdateScoreLeaderboards(ctx, base);
    // the scores go up: the song's name goes to the GoCentral server's status page too
    if (ctx.r3.u32 & 0xFF) band3::online::ScoresUploading();
}

// BandProfile::UpdatePerformanceData: each player's and the band's stats for the
// song, later sent by RecordPerformance
extern "C" REX_FUNC(BandProfile__UpdatePerformanceData) {
    if (SavesBlocked()) return;
    __imp__BandProfile__UpdatePerformanceData(ctx, base);
}

// AccomplishmentManager's song and setlist completion: career goals
extern "C" REX_FUNC(AccomplishmentManager__HandlePreSongCompleted) {
    if (SavesBlocked()) return;
    __imp__AccomplishmentManager__HandlePreSongCompleted(ctx, base);
}

extern "C" REX_FUNC(AccomplishmentManager__HandleSongCompleted) {
    if (SavesBlocked()) return;
    __imp__AccomplishmentManager__HandleSongCompleted(ctx, base);
}

extern "C" REX_FUNC(AccomplishmentManager__HandleSetlistCompleted) {
    if (SavesBlocked()) return;
    __imp__AccomplishmentManager__HandleSetlistCompleted(ctx, base);
}

// Solo stars -----------------------------------------------------------------------
//
// Each player's star thresholds come from SongDB's base scores
// (MultiplayerAnalyzer::PostLoad, one PlayerScoreInfo per player, with its track
// type and difficulty), but Scoring::GetPlayerScoreInfo finds them by track type
// alone: two guitarists both got the first's, so one on Easy beside one on
// Expert was judged against Expert's (and the gold cap followed the first's
// difficulty). The Player functions that ask for a player's stars set which
// difficulty to look for.

extern "C" void __imp__Scoring__GetPlayerScoreInfo(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Player__GetNumStars(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Player__GetNumStarsFloat(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Player__GetScoreForStars(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__GetNumStars(PPCContext& ctx, uint8_t* base);
REX_EXTERN(SongDB__GetBaseScores);

namespace {
constexpr uint32_t kTheSongDB = 0x82E023F8;  // SongDB*
// Player: its BandUser* +0x260; BandUser: Difficulty +0x8
constexpr uint32_t kPlayerUser = 0x260;
constexpr uint32_t kBandUserDifficulty = 0x8;
// PlayerScoreInfo, 32 bytes: TrackType +0, Difficulty +4
constexpr uint32_t kScoreInfoSize = 32;
constexpr uint32_t kScoreInfoDifficulty = 4;

// the difficulty of the player whose stars are being worked out, or -1
thread_local int32_t t_star_difficulty = -1;
// and in a Tug of War, their track
thread_local int32_t t_star_track = -1;

// runs a Player star function with its player's difficulty set
template <void (*Original)(PPCContext&, uint8_t*)>
void WithPlayerDifficulty(PPCContext& ctx, uint8_t* base) {
    const uint32_t user = Load32(base, ctx.r3.u32 + kPlayerUser);
    const int32_t previous = t_star_difficulty;
    const int32_t previous_track = t_star_track;
    if (g_shared_part && user) {
        t_star_difficulty = static_cast<int32_t>(Load32(base, user + kBandUserDifficulty));
        if (band3::head_to_head::TakingTurns()) {
            t_star_track = static_cast<int32_t>(Load32(base, ctx.r3.u32 + band3::guest::kPlayerTrack));
        }
    }
    Original(ctx, base);
    t_star_difficulty = previous;
    t_star_track = previous_track;
}

// In a Tug of War two players on one difficulty play different notes (each
// their own turns), so each has base scores of their own: MultiplayerAnalyzer
// makes one per player in the order of the PlayerTrackConfigList's configs
// (MultiplayerAnalyzer::Configure, PostLoad). The base score of the config
// handed `track`, when it's of `type` and `difficulty`; 0 when not.
uint32_t TrackScoreInfo(uint8_t* base, uint32_t begin, uint32_t end, int32_t track, int32_t type,
                        int32_t difficulty) {
    namespace guest = band3::guest;
    const uint32_t list = guest::TrackConfigs(base);
    if (!list) return 0;
    uint32_t entry = begin;
    const uint32_t configs_end = Load32(base, list + guest::kTrackConfigsEnd);
    for (uint32_t c = Load32(base, list + guest::kTrackConfigsBegin); c < configs_end && entry < end;
         c += guest::kTrackConfigSize, entry += kScoreInfoSize) {
        if (static_cast<int32_t>(Load32(base, c + guest::kTrackConfigTrack)) != track) continue;
        const bool matches = static_cast<int32_t>(Load32(base, entry)) == type &&
                             static_cast<int32_t>(Load32(base, entry + kScoreInfoDifficulty)) ==
                                 difficulty;
        return matches ? entry : 0;
    }
    return 0;
}
}  // namespace

// Scoring::GetPlayerScoreInfo(TrackType): with a player's difficulty set, the
// base score of that type at that difficulty (22-fret pro guitar and bass
// falling back to 17-fret, as the game's own lookup does)
extern "C" REX_FUNC(Scoring__GetPlayerScoreInfo) {
    const int32_t difficulty = t_star_difficulty;
    if (difficulty >= 0) {
        const int32_t type = ctx.r4.s32;
        PPCContext call = CallContext(ctx.r1.u32, ctx.r13);
        call.r3.u64 = Load32(base, kTheSongDB);
        SongDB__GetBaseScores(call, base);
        const uint32_t begin = Load32(base, call.r3.u32);
        const uint32_t end = Load32(base, call.r3.u32 + 4);
        if (t_star_track >= 0) {
            if (const uint32_t own = TrackScoreInfo(base, begin, end, t_star_track, type, difficulty)) {
                ctx.r3.u64 = own;
                return;
            }
        }
        for (const int32_t t : {type, FallbackType(type)}) {
            for (uint32_t e = begin; t >= 0 && e < end; e += kScoreInfoSize) {
                if (static_cast<int32_t>(Load32(base, e)) == t &&
                    static_cast<int32_t>(Load32(base, e + kScoreInfoDifficulty)) == difficulty) {
                    ctx.r3.u64 = e;
                    return;
                }
            }
        }
    }
    __imp__Scoring__GetPlayerScoreInfo(ctx, base);
}

// Player::GetNumStars, GetNumStarsFloat, GetScoreForStars(int), and
// GemPlayer::GetNumStars (through GetStarsForScore): the player's solo stars,
// through Scoring's
extern "C" REX_FUNC(Player__GetNumStars) {
    WithPlayerDifficulty<__imp__Player__GetNumStars>(ctx, base);
}

extern "C" REX_FUNC(Player__GetNumStarsFloat) {
    WithPlayerDifficulty<__imp__Player__GetNumStarsFloat>(ctx, base);
}

extern "C" REX_FUNC(Player__GetScoreForStars) {
    WithPlayerDifficulty<__imp__Player__GetScoreForStars>(ctx, base);
}

extern "C" REX_FUNC(GemPlayer__GetNumStars) {
    WithPlayerDifficulty<__imp__GemPlayer__GetNumStars>(ctx, base);
}

// Rock Band 3 Deluxe's note counts ----------------------------------------------
//
// Deluxe counts each player's hits, misses and notes let by in a callback object
// per instrument (dx/track/callbacks: fc_<instrument>_callback, made by
// dx_create_instrument_callback from dx_add_player_sinks, then added to the
// player), and keeps the counts and full-combo flags in script variables named
// for the instrument (num_gems_pass_guitar, guitar_combo_broken). Two guitarists
// shared them all: the second's callback replaced the first's, so both tracks'
// end-of-song count of missed notes (and full-combo ring, and results FC mark)
// were the second player's.
//
// So a later player of an instrument gets a key of its own,
// <instrument>_slot<slot> (guitar_slot1). Its callback is made with that key, so the variables the callback
// sets are its own, and it's the callback added to that player. Where Deluxe
// reads or sets one of those variables by a player's instrument for a later
// player (its callback's $this, or $player in a loop over the players), it's the
// key's. One set for no player (Deluxe's reset each song) is set for every key
// too. Deluxe's scripts stay as they are, and with no part shared nothing
// changes. A later player's callback object stays after its song, as the first
// player's does, until a song with that key makes another.

extern "C" void __imp__DataArray__Execute(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__DataVar(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__DataSetVar(PPCContext& ctx, uint8_t* base);
REX_EXTERN(DataNode__Evaluate);
REX_EXTERN(DataNode__GetObj);
REX_EXTERN(DataNode__op_assign);
REX_EXTERN(DataVariable);

namespace {
// DataArray: nodes +0, size (short) +8; a DataNode is 8 bytes, value +0, type +4
constexpr uint32_t kArraySize = 8;
constexpr uint32_t kNodeSize = 8;
// gDataThis, the script's $this (DataThis)
constexpr uint32_t kDataThis = 0x82E05DB4;
// a DataNode below the hooked frame, above the calls' frames (CallContext)
constexpr uint32_t kTempNode = 0x300;

// the variables Deluxe keeps a player's counts in: prefix + instrument, or
// instrument + suffix
constexpr std::string_view kKeyedPrefixes[] = {"num_gems_hit_", "num_gems_pass_", "num_gems_miss_",
                                               "solo_box_up_"};
constexpr std::string_view kKeyedSuffixes[] = {"_firstnote", "_finalnote", "_missed_once",
                                               "_combo_broken"};

struct DeluxeKey {
    std::string instrument;
    std::string key;  // <instrument>_slot<slot>
};

// Scripts run on the game's thread alone, so none of this is locked.
// the symbols (their text's guest address) of the commands looked for
struct DeluxeSymbols {
    bool ready = false;
    uint32_t add_player_sinks = 0;
    uint32_t create_callback = 0;
    uint32_t add_sink = 0;
    uint32_t player = 0;
    uint32_t vocals = 0;
} g_dx;
// since the last dx_add_player_sinks: each instrument's first player, each later
// player's key, and each callback object's player (guest addresses)
std::map<std::string, uint32_t, std::less<>> g_dx_first;
std::map<uint32_t, DeluxeKey> g_dx_later;
std::map<uint32_t, uint32_t> g_dx_callbacks;
// symbols made for keyed names: a symbol lasts for good
std::unordered_map<std::string, uint32_t> g_dx_symbols;

struct Node {
    uint32_t value = 0;
    uint32_t type = 0;
};

std::string_view GuestText(uint8_t* base, uint32_t addr) {
    if (!addr) return {};
    const char* s = reinterpret_cast<const char*>(base + addr);
    return {s, strnlen(s, 256)};
}

uint32_t SymbolOf(uint32_t r1, const PPCRegister& r13, uint8_t* base, const std::string& text) {
    if (const auto it = g_dx_symbols.find(text); it != g_dx_symbols.end()) return it->second;
    PPCContext call = CallContext(r1, r13);
    const uint32_t value = band3::Symbol(call, base, text.c_str()).value(base);
    if (value) g_dx_symbols.emplace(text, value);
    return value;
}

int ArraySize(uint8_t* base, uint32_t array) {
    return static_cast<int16_t>(REX_LOAD_U16(array + kArraySize));
}

// node `index` of `array`, evaluated (copied: evaluation reuses its nodes)
Node Evaluate(uint32_t r1, const PPCRegister& r13, uint8_t* base, uint32_t array, int index) {
    PPCContext call = CallContext(r1, r13);
    call.r3.u64 = Load32(base, array) + index * kNodeSize;
    DataNode__Evaluate(call, base);
    return {Load32(base, call.r3.u32), Load32(base, call.r3.u32 + 4)};
}

// a symbol's or string's text
std::string NodeText(uint8_t* base, const Node& n) {
    if (n.type == band3::kDataSymbol) return std::string(GuestText(base, n.value));
    if (n.type == band3::kDataString) return std::string(GuestText(base, Load32(base, n.value)));
    return {};
}

// runs the command with a symbol in place of its node `index`
template <void (*Original)(PPCContext&, uint8_t*)>
void RunWithSymbol(PPCContext& ctx, uint8_t* base, uint32_t array, int index, uint32_t symbol) {
    const uint32_t node = Load32(base, array) + index * kNodeSize;
    const uint32_t value = Load32(base, node);
    const uint32_t type = Load32(base, node + 4);
    REX_STORE_U32(node, symbol);
    REX_STORE_U32(node + 4, band3::kDataSymbol);
    Original(ctx, base);
    REX_STORE_U32(node, value);
    REX_STORE_U32(node + 4, type);
}

// `name` with `key` for `instrument`, when it's a variable Deluxe keeps a
// player's counts in
std::optional<std::string> KeyedName(std::string_view name, std::string_view instrument,
                                     std::string_view key) {
    for (const std::string_view prefix : kKeyedPrefixes) {
        if (name.size() == prefix.size() + instrument.size() && name.starts_with(prefix) &&
            name.ends_with(instrument)) {
            return std::string(prefix) + std::string(key);
        }
    }
    for (const std::string_view suffix : kKeyedSuffixes) {
        if (name.size() == instrument.size() + suffix.size() && name.starts_with(instrument) &&
            name.ends_with(suffix)) {
            return std::string(key) + std::string(suffix);
        }
    }
    return std::nullopt;
}

// the object the scripts call `name`, or 0
uint32_t FindObject(uint32_t r1, const PPCRegister& r13, uint8_t* base, const std::string& name) {
    const uint32_t symbol = SymbolOf(r1, r13, base, name);
    if (!symbol) return 0;
    const uint32_t node = r1 - kTempNode;
    REX_STORE_U32(node, symbol);
    REX_STORE_U32(node + 4, band3::kDataSymbol);
    PPCContext call = CallContext(r1, r13);
    call.r3.u64 = node;
    call.r4.u64 = 0;
    DataNode__GetObj(call, base);
    return call.r3.u32;
}

// the script variable a symbol names
uint32_t Variable(uint32_t r1, const PPCRegister& r13, uint8_t* base, uint32_t symbol) {
    PPCContext call = CallContext(r1, r13);
    call.r3.u64 = symbol;
    DataVariable(call, base);
    return call.r3.u32;
}

void Assign(uint32_t r1, const PPCRegister& r13, uint8_t* base, uint32_t to, uint32_t from) {
    PPCContext call = CallContext(r1, r13);
    call.r3.u64 = to;
    call.r4.u64 = from;
    DataNode__op_assign(call, base);
}

// sets variable `name` to 0, as Deluxe's reset each song leaves its own
void ClearVariable(uint32_t r1, const PPCRegister& r13, uint8_t* base, const std::string& name) {
    const uint32_t symbol = SymbolOf(r1, r13, base, name);
    if (!symbol) return;
    const uint32_t zero = r1 - kTempNode;
    REX_STORE_U32(zero, 0);
    REX_STORE_U32(zero + 4, band3::kDataInt);
    Assign(r1, r13, base, Variable(r1, r13, base, symbol), zero);
}

// sets variable `to` to variable `from`'s value
void CopyVariable(uint32_t r1, const PPCRegister& r13, uint8_t* base, const std::string& from,
                  const std::string& to) {
    const uint32_t from_symbol = SymbolOf(r1, r13, base, from);
    const uint32_t to_symbol = SymbolOf(r1, r13, base, to);
    if (!from_symbol || !to_symbol) return;
    Assign(r1, r13, base, Variable(r1, r13, base, to_symbol), Variable(r1, r13, base, from_symbol));
}

// the player a script is counting for: its callback's when $this is one, or
// $player's
uint32_t ScriptPlayer(uint32_t r1, const PPCRegister& r13, uint8_t* base) {
    if (const auto it = g_dx_callbacks.find(Load32(base, kDataThis)); it != g_dx_callbacks.end()) {
        return it->second;
    }
    const uint32_t player = Variable(r1, r13, base, g_dx.player);
    return Load32(base, player + 4) == band3::kDataObject ? Load32(base, player) : 0;
}

bool IsFirstPlayer(uint32_t player) {
    for (const auto& [instrument, first] : g_dx_first) {
        if (first == player) return true;
    }
    return false;
}

void PrepareDeluxeSymbols(PPCContext& ctx, uint8_t* base) {
    g_dx.ready = true;
    g_dx.add_player_sinks = SymbolOf(ctx.r1.u32, ctx.r13, base, "dx_add_player_sinks");
    g_dx.create_callback = SymbolOf(ctx.r1.u32, ctx.r13, base, "dx_create_instrument_callback");
    g_dx.add_sink = SymbolOf(ctx.r1.u32, ctx.r13, base, "add_sink");
    g_dx.player = SymbolOf(ctx.r1.u32, ctx.r13, base, "player");
    g_dx.vocals = SymbolOf(ctx.r1.u32, ctx.r13, base, "vocals");
}

// {dx_create_instrument_callback instrument player slot}: a later player of the
// instrument gets a callback by its key
void CreateCallback(PPCContext& ctx, uint8_t* base, uint32_t array) {
    const uint32_t r1 = ctx.r1.u32;
    const Node instrument = Evaluate(r1, ctx.r13, base, array, 1);
    const Node player = Evaluate(r1, ctx.r13, base, array, 2);
    const Node slot = Evaluate(r1, ctx.r13, base, array, 3);
    const std::string name = NodeText(base, instrument);
    if (instrument.type != band3::kDataSymbol || name.empty() || instrument.value == g_dx.vocals ||
        player.type != band3::kDataObject || !player.value) {
        __imp__DataArray__Execute(ctx, base);
        return;
    }

    const auto first = g_dx_first.find(name);
    if (first == g_dx_first.end() || first->second == player.value) {
        g_dx_first[name] = player.value;
        g_dx_later.erase(player.value);
        __imp__DataArray__Execute(ctx, base);
        if (const uint32_t callback = FindObject(r1, ctx.r13, base, "fc_" + name + "_callback")) {
            g_dx_callbacks[callback] = player.value;
        }
        return;
    }

    const int32_t slot_num = slot.type == band3::kDataInt
                                 ? static_cast<int32_t>(slot.value)
                                 : static_cast<int32_t>(g_dx_later.size()) + 1;
    const std::string key = name + "_slot" + std::to_string(slot_num);
    const uint32_t key_symbol = SymbolOf(r1, ctx.r13, base, key);
    if (!key_symbol) {
        __imp__DataArray__Execute(ctx, base);
        return;
    }
    g_dx_later[player.value] = {name, key};
    // its counts start afresh, as its callback's do
    for (const std::string_view prefix : kKeyedPrefixes) {
        ClearVariable(r1, ctx.r13, base, std::string(prefix) + key);
    }
    for (const std::string_view suffix : kKeyedSuffixes) {
        ClearVariable(r1, ctx.r13, base, key + std::string(suffix));
    }
    RunWithSymbol<__imp__DataArray__Execute>(ctx, base, array, 1, key_symbol);
    if (const uint32_t callback = FindObject(r1, ctx.r13, base, "fc_" + key + "_callback")) {
        g_dx_callbacks[callback] = player.value;
    }
    REXLOG_INFO("duplicate_parts: Deluxe counts player slot {}'s {} notes as {}", slot_num, name,
                key);
}

// a later player's own callback symbol, when `name` is its instrument's shared
// fc_<instrument>_callback, or 0
uint32_t OwnCallback(uint32_t r1, const PPCRegister& r13, uint8_t* base, uint32_t player,
                     std::string_view name) {
    const auto it = g_dx_later.find(player);
    if (it == g_dx_later.end() || name != "fc_" + it->second.instrument + "_callback") return 0;
    return SymbolOf(r1, r13, base, "fc_" + it->second.key + "_callback");
}

// {$player add_sink fc_<instrument>_callback ...}, or since Deluxe's c64c3c7
// (in r1774) {$player add_sink {sprint "fc_" {$player instrument} "_callback"}
// ...}: a later player's own callback
bool AddSink(PPCContext& ctx, uint8_t* base, uint32_t array) {
    const uint32_t nodes = Load32(base, array);
    const uint32_t sink_type = Load32(base, nodes + 2 * kNodeSize + 4);
    if (Load32(base, nodes + 4) != band3::kDataVar ||
        (sink_type != band3::kDataSymbol && sink_type != band3::kDataCommand)) {
        return false;
    }
    const Node who = Evaluate(ctx.r1.u32, ctx.r13, base, array, 0);
    if (who.type != band3::kDataObject || !g_dx_later.contains(who.value)) return false;
    const std::string sink = NodeText(base, Evaluate(ctx.r1.u32, ctx.r13, base, array, 2));
    const uint32_t own = OwnCallback(ctx.r1.u32, ctx.r13, base, who.value, sink);
    if (!own) return false;
    RunWithSymbol<__imp__DataArray__Execute>(ctx, base, array, 2, own);
    REXLOG_INFO("duplicate_parts: {} added in place of {}", GuestText(base, own), sink);
    return true;
}

// {$cb ...} where $cb names fc_<instrument>_callback, as Deluxe's
// dx_reset_dropped_in_player has it for a player who drops in: a later
// player's own callback
bool CallbackByVariable(PPCContext& ctx, uint8_t* base, uint32_t array) {
    const std::string name = NodeText(base, Evaluate(ctx.r1.u32, ctx.r13, base, array, 0));
    if (!name.starts_with("fc_") || !name.ends_with("_callback")) return false;
    const uint32_t player = ScriptPlayer(ctx.r1.u32, ctx.r13, base);
    const uint32_t own = OwnCallback(ctx.r1.u32, ctx.r13, base, player, name);
    if (!own) return false;
    RunWithSymbol<__imp__DataArray__Execute>(ctx, base, array, 0, own);
    REXLOG_DEBUG("duplicate_parts: {} in place of {}", GuestText(base, own), name);
    return true;
}

// whether {dx_add_player_sinks [all]} adds every player's sinks afresh: Deluxe
// before c64c3c7 (in r1774) had no argument, and since passes FALSE when it
// only adds the players who dropped in mid-song
bool AddsAllSinks(PPCContext& ctx, uint8_t* base, uint32_t array) {
    if (ArraySize(base, array) < 2) return true;
    const Node all = Evaluate(ctx.r1.u32, ctx.r13, base, array, 1);
    return !(all.type == band3::kDataInt && all.value == 0);
}

// {var name} and {set_var name value}: a later player's variable by its key
template <void (*Original)(PPCContext&, uint8_t*)>
void KeyedVariable(PPCContext& ctx, uint8_t* base, bool sets) {
    const uint32_t array = ctx.r4.u32;
    if (g_dx_later.empty() || ArraySize(base, array) < 2) {
        Original(ctx, base);
        return;
    }
    const uint32_t r1 = ctx.r1.u32;
    const std::string name = NodeText(base, Evaluate(r1, ctx.r13, base, array, 1));
    const uint32_t player = ScriptPlayer(r1, ctx.r13, base);
    if (const auto it = g_dx_later.find(player); it != g_dx_later.end()) {
        if (const auto keyed = KeyedName(name, it->second.instrument, it->second.key)) {
            if (const uint32_t symbol = SymbolOf(r1, ctx.r13, base, *keyed)) {
                RunWithSymbol<Original>(ctx, base, array, 1, symbol);
                return;
            }
        }
        Original(ctx, base);
        return;
    }
    Original(ctx, base);
    // set for no player in particular: for every key too
    if (!sets || IsFirstPlayer(player)) return;
    for (const auto& [later, k] : g_dx_later) {
        if (const auto keyed = KeyedName(name, k.instrument, k.key)) {
            CopyVariable(r1, ctx.r13, base, name, *keyed);
        }
    }
}
}  // namespace

bool band3::duplicate_parts::RunDeluxeCommand(PPCContext& ctx, uint8_t* base) {
    if (!SharingOn()) return false;
    const uint32_t array = ctx.r4.u32;
    const int size = ArraySize(base, array);
    if (size < 1) return false;
    const uint32_t nodes = Load32(base, array);
    if (Load32(base, nodes + 4) == band3::kDataSymbol) {
        if (!g_dx.ready) PrepareDeluxeSymbols(ctx, base);
        const uint32_t first = Load32(base, nodes);
        if (first == g_dx.add_player_sinks) {
            // a song's players (or the song's again, after someone joins
            // before it starts); players dropping in mid-song are added to
            // those already counted
            if (AddsAllSinks(ctx, base, array)) {
                g_dx_first.clear();
                g_dx_later.clear();
                g_dx_callbacks.clear();
            }
            return false;
        }
        if (first == g_dx.create_callback && size >= 4) {
            CreateCallback(ctx, base, array);
            return true;
        }
        return false;
    }
    if (g_dx_later.empty() || size < 2 || Load32(base, nodes + 4) != band3::kDataVar) return false;
    if (size >= 3 && Load32(base, nodes + kNodeSize + 4) == band3::kDataSymbol &&
        Load32(base, nodes + kNodeSize) == g_dx.add_sink) {
        return AddSink(ctx, base, array);
    }
    return CallbackByVariable(ctx, base, array);
}

extern "C" REX_FUNC(DataVar) { KeyedVariable<__imp__DataVar>(ctx, base, false); }

extern "C" REX_FUNC(DataSetVar) { KeyedVariable<__imp__DataSetVar>(ctx, base, true); }
