#include "src/Hooks/two_lanes.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/guest_layout.h"
#include "src/Hooks/duplicate_parts.h"
#include "src/Hooks/head_to_head.h"
#include "src/Hooks/open_tap_model.h"
#include "src/Hooks/two_lane_model.h"
#include "src/Input/input_system.h"
#include "src/Input/song_state.h"
#include "src/settings.h"

// Two lanes (gamepad_two_lanes): PART GUITAR and PART BASS on two lanes, for a
// player on a gamepad or the keyboard, as Rock Band Blitz plays.
//
// The chart: once the song is read (SongDB::PostLoad, before SetupPhrases and
// the base scores), each note of the player's track gets its lanes from
// two_lane_model.h's Reduce, on every difficulty, so practice and a difficulty
// changed mid-song have it too. No note goes or moves, so everything the game
// keeps by note number (overdrive and solo phrases) holds, and base scores and
// star thresholds come from the two-lane chart by themselves. Every note is
// strummed (gamepad_guitar.h does it), so HOPOs, open notes and taps become
// ordinary notes.
//
// Rolls and trills keep their lanes apart from the notes. A tremolo roll's are
// read off the note it's on (GetRollingSlotsAtTick). A trill is played by
// hammering on without strumming, which the pad's strums would count against,
// so there are none: its notes alternate lanes and are hit one by one. Those
// lists are shared by a part's tracks (duplicate_parts.cpp), so they stay as
// they are and only the reads by a two-lane track change.
//
// Only a player's own track changes: someone on a real guitar beside them has a
// track of their own (duplicate_parts.cpp). Two players on one track, in a song
// with too many to clone it, both have to want it; so do both players in head
// to head, who'd otherwise not play the same chart. Not while the band is
// online: the other consoles have the song's own chart.
//
// rb3-xenon: src/system/beatmatch (GameGem.h, SongData.cpp,
// TrackWatcherImpl.cpp, BaseGuitarTrackWatcherImpl.cpp),
// src/band3/game/SongDB.cpp, src/band3/bandtrack/GemManager.cpp.

extern "C" void __imp__SongData__GetRollingSlotsAtTick(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__GetTrillSlotsAtTick(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__TrillStartsAt(PPCContext& ctx, uint8_t* base);
REX_EXTERN(BandUserMgr__GetUserFromSlot);
REX_EXTERN(BandUserMgr__GetUserFromPad);

namespace {

namespace guest = band3::guest;
namespace model = band3::two_lanes;

constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
// LocalBandUser: its vbtable +4, whose +8 is where its BandUser is from there
// (rb3e_events.cpp)
constexpr uint32_t kLocalBandUser_Vbtable = 4;
constexpr uint32_t kVbtable_BandUser = 8;
// TrackType
constexpr uint32_t kTrackGuitar = 1;
constexpr uint32_t kTrackBass = 2;
// PlayerTrackConfig: the player's band slot +24 (-1 for the game's own singer),
// whether they're on another console (bool) +28
constexpr uint32_t kConfigSlot = 24;
constexpr uint32_t kConfigRemote = 28;

// SongData: mTrackDifficulties (vector<int>) +80, mGemDBs (a GameGemDB* per
// track) +176; GameGemDB: vector<GameGemList*> +0, one per difficulty
constexpr uint32_t kSongData_TrackDifficulties = 80;
constexpr uint32_t kSongData_GemDBs = 176;
// GameGemList: std::vector<GameGem> at +4
constexpr uint32_t kGemList_Begin = 4;
constexpr uint32_t kGemList_End = 8;
// GameGem, 68 bytes
constexpr uint32_t kGemSize = 68;
constexpr uint32_t kGem_Ms = 0;       // float
constexpr uint32_t kGem_Tick = 4;     // int
constexpr uint32_t kGem_Slots = 0xC;  // a bit per lane
constexpr uint32_t kGem_Flags = 0x10;
constexpr uint8_t kGemNoStrum = 0x40;  // a HOPO (mForceStrum, as rb3-xenon names it)
constexpr uint32_t kGem_Mark = 0x38;   // open_tap_model.h's

// what a note was, for a track copied from a two-lane one
struct OwnNote {
    uint32_t slots;
    uint32_t mark;
    uint8_t flags;
};

struct Song {
    uint32_t song_data = 0;
    // the tracks on two lanes, and their notes as they were, by difficulty
    std::map<int32_t, std::vector<std::vector<OwnNote>>> tracks;
};
std::mutex g_mutex;
Song g_song;
// g_song has tracks: all the hooks below look at in any other song
std::atomic<bool> g_active{false};

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x400;
    call.r13 = ctx.r13;
    return call;
}

// a GameGemList's notes
struct Gems {
    uint32_t begin = 0;
    uint32_t count = 0;
    uint32_t At(uint32_t i) const { return begin + i * kGemSize; }
};
Gems GemsOf(uint8_t* base, uint32_t list) {
    if (!list) return {};
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const uint32_t end = REX_LOAD_U32(list + kGemList_End);
    return end > begin ? Gems{begin, (end - begin) / kGemSize} : Gems{};
}

// a track's GameGemList for each difficulty
std::vector<uint32_t> TrackLists(uint8_t* base, uint32_t song_data, int32_t track) {
    std::vector<uint32_t> lists;
    const uint32_t dbs = REX_LOAD_U32(song_data + kSongData_GemDBs);
    const uint32_t count = (REX_LOAD_U32(song_data + kSongData_GemDBs + 4) - dbs) / 4;
    if (track < 0 || static_cast<uint32_t>(track) >= count) return lists;
    const uint32_t db = REX_LOAD_U32(dbs + track * 4);
    if (!db) return lists;
    const uint32_t end = REX_LOAD_U32(db + 4);
    for (uint32_t l = REX_LOAD_U32(db); l < end; l += 4) lists.push_back(REX_LOAD_U32(l));
    return lists;
}

// puts one difficulty's chart on two lanes; returns its notes as they were
std::vector<OwnNote> PutOnTwoLanes(uint8_t* base, uint32_t list) {
    const Gems gems = GemsOf(base, list);
    std::vector<OwnNote> own;
    std::vector<model::Note> notes;
    own.reserve(gems.count);
    notes.reserve(gems.count);
    for (uint32_t i = 0; i < gems.count; i++) {
        const uint32_t gem = gems.At(i);
        own.push_back({REX_LOAD_U32(gem + kGem_Slots), REX_LOAD_U32(gem + kGem_Mark),
                       REX_LOAD_U8(gem + kGem_Flags)});
        notes.push_back(
            {std::bit_cast<float>(REX_LOAD_U32(gem + kGem_Ms)), own.back().slots,
             (band3::open_tap::DecodeMark(own.back().mark) & band3::open_tap::kOpen) != 0});
    }
    const std::vector<uint32_t> lanes = model::Reduce(notes);
    for (uint32_t i = 0; i < gems.count; i++) {
        const uint32_t gem = gems.At(i);
        REX_STORE_U32(gem + kGem_Slots, lanes[i]);
        REX_STORE_U32(gem + kGem_Mark, 0);
        REX_STORE_U8(gem + kGem_Flags, static_cast<uint8_t>(own[i].flags & ~kGemNoStrum));
    }
    return own;
}

// The BandUser in a band slot and the one on a pad, or 0
uint32_t UserInSlot(const PPCContext& ctx, uint8_t* base, uint32_t mgr, int32_t slot) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = mgr;
    call.r4.s64 = slot;
    BandUserMgr__GetUserFromSlot(call, base);
    return call.r3.u32;
}
uint32_t UserOnPad(const PPCContext& ctx, uint8_t* base, uint32_t mgr, uint32_t pad) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = mgr;
    call.r4.u64 = pad;
    BandUserMgr__GetUserFromPad(call, base);
    const uint32_t local = call.r3.u32;
    if (!local) return 0;
    const uint32_t vbase = local + kLocalBandUser_Vbtable;
    return vbase + REX_LOAD_U32(REX_LOAD_U32(vbase) + kVbtable_BandUser);
}

// one of the song's players on an instrument
struct Part {
    int32_t track = -1;
    int pad = -1;           // -1 unless they play as a guitar on a gamepad or the keyboard
    bool two_lane = false;  // on guitar or bass, on such a pad
};

std::vector<Part> ReadParts(const PPCContext& ctx, uint8_t* base) {
    std::vector<Part> parts;
    const uint32_t list = guest::TrackConfigs(base);
    const uint32_t mgr = REX_LOAD_U32(kTheBandUserMgr);
    if (!list || !mgr) return parts;
    std::array<uint32_t, 4> on_pad{};
    for (uint32_t pad = 0; pad < on_pad.size(); pad++) {
        if (band3::input::GuitarPadOf(pad) != band3::input::GuitarPad::kNone) {
            on_pad[pad] = UserOnPad(ctx, base, mgr, pad);
        }
    }
    const uint32_t end = REX_LOAD_U32(list + guest::kTrackConfigsEnd);
    for (uint32_t c = REX_LOAD_U32(list + guest::kTrackConfigsBegin); c < end;
         c += guest::kTrackConfigSize) {
        const uint32_t type = REX_LOAD_U32(c + guest::kTrackConfigType);
        if (type >= guest::kTrackNone || type == guest::kTrackVocals) continue;
        Part part;
        part.track = static_cast<int32_t>(REX_LOAD_U32(c + guest::kTrackConfigTrack));
        const int32_t slot = static_cast<int32_t>(REX_LOAD_U32(c + kConfigSlot));
        if (slot >= 0 && slot < 4 && !REX_LOAD_U8(c + kConfigRemote)) {
            const uint32_t user = UserInSlot(ctx, base, mgr, slot);
            for (size_t pad = 0; user && pad < on_pad.size(); pad++) {
                if (on_pad[pad] == user) part.pad = static_cast<int>(pad);
            }
        }
        part.two_lane = part.track >= 0 && part.pad >= 0 &&
                        (type == kTrackGuitar || type == kTrackBass);
        parts.push_back(part);
    }
    return parts;
}

// tells the input which pads play two lanes: those whose track is on them
void SetPads(const std::vector<Part>& parts) {
    uint32_t pads = 0;
    for (const Part& part : parts) {
        if (part.two_lane && band3::two_lanes::OnTwoLanes(part.track)) pads |= 1u << part.pad;
    }
    band3::input::SetTwoLanePads(pads);
}

// `track` of `song_data` is on two lanes
bool TwoLaneTrack(uint32_t song_data, int32_t track) {
    if (!g_active.load(std::memory_order_relaxed)) return false;
    std::lock_guard lock(g_mutex);
    return g_song.song_data == song_data && g_song.tracks.contains(track);
}

}  // namespace

namespace band3::two_lanes {

void ForgetSong() {
    g_active.store(false, std::memory_order_relaxed);
    band3::input::SetTwoLanePads(0);
    std::lock_guard lock(g_mutex);
    g_song = {};
}

void OnSongLoaded(PPCContext& ctx, uint8_t* base, uint32_t song_data) {
    ForgetSong();
    if (!REXCVAR_GET(gamepad_two_lanes) || !song_data) return;
    if (band3::duplicate_parts::BandOnline()) {
        REXLOG_INFO("Two lanes: off while the band is online");
        return;
    }
    const std::vector<Part> parts = ReadParts(ctx, base);
    const auto all_want = [&](auto&& of) {
        for (const Part& part : parts) {
            if (of(part) && !part.two_lane) return false;
        }
        return true;
    };
    if (band3::head_to_head::Active() && !all_want([](const Part&) { return true; })) {
        REXLOG_INFO("Two lanes: off in head to head, as one of the players isn't on a gamepad");
        return;
    }

    Song song;
    song.song_data = song_data;
    for (const Part& part : parts) {
        if (!part.two_lane || song.tracks.contains(part.track)) continue;
        if (!all_want([&](const Part& other) { return other.track == part.track; })) {
            REXLOG_INFO("Two lanes: off for player {}, who shares track {} with a player on "
                        "five lanes",
                        part.pad + 1, part.track);
            continue;
        }
        std::vector<std::vector<OwnNote>>& own = song.tracks[part.track];
        size_t notes = 0;
        for (const uint32_t list : TrackLists(base, song_data, part.track)) {
            own.push_back(PutOnTwoLanes(base, list));
            notes += own.back().size();
        }
        REXLOG_INFO("Two lanes: player {}'s track {} is on two lanes ({} notes over every "
                    "difficulty); the song saves no scores",
                    part.pad + 1, part.track, notes);
    }
    if (song.tracks.empty()) return;
    {
        std::lock_guard lock(g_mutex);
        g_song = std::move(song);
    }
    g_active.store(true, std::memory_order_relaxed);
    SetPads(parts);
}

void OnTrackCloned(uint8_t* base, uint32_t song_data, uint32_t source, uint32_t clone) {
    if (!TwoLaneTrack(song_data, static_cast<int32_t>(source))) return;
    std::lock_guard lock(g_mutex);
    const auto& own = g_song.tracks[static_cast<int32_t>(source)];
    const std::vector<uint32_t> lists = TrackLists(base, song_data, static_cast<int32_t>(clone));
    for (size_t d = 0; d < lists.size() && d < own.size(); d++) {
        const Gems gems = GemsOf(base, lists[d]);
        if (gems.count != own[d].size()) continue;
        for (uint32_t i = 0; i < gems.count; i++) {
            const uint32_t gem = gems.At(i);
            REX_STORE_U32(gem + kGem_Slots, own[d][i].slots);
            REX_STORE_U32(gem + kGem_Mark, own[d][i].mark);
            REX_STORE_U8(gem + kGem_Flags, own[d][i].flags);
        }
    }
    REXLOG_INFO("Two lanes: track {}, a copy of track {}, has its five lanes back", clone, source);
}

void OnPlayerJoined(PPCContext& ctx, uint8_t* base) {
    if (g_active.load(std::memory_order_relaxed)) SetPads(ReadParts(ctx, base));
}

bool SongHasTwoLanes() { return g_active.load(std::memory_order_relaxed); }

bool OnTwoLanes(int32_t track) {
    if (!SongHasTwoLanes()) return false;
    std::lock_guard lock(g_mutex);
    return g_song.tracks.contains(track);
}

}  // namespace band3::two_lanes

// unsigned int SongData::GetRollingSlotsAtTick(int track, int tick) const: the
// lanes of the tremolo roll there, 0 for none. On two lanes, those of the note
// it's on.
extern "C" REX_FUNC(SongData__GetRollingSlotsAtTick)
{
    const uint32_t song_data = ctx.r3.u32;
    const int32_t track = ctx.r4.s32;
    const int32_t tick = ctx.r5.s32;
    __imp__SongData__GetRollingSlotsAtTick(ctx, base);
    if (!ctx.r3.u32 || !TwoLaneTrack(song_data, track)) return;
    const std::vector<uint32_t> lists = TrackLists(base, song_data, track);
    const uint32_t diffs = REX_LOAD_U32(song_data + kSongData_TrackDifficulties);
    const uint32_t diff = diffs ? REX_LOAD_U32(diffs + track * 4) : 0;
    const Gems gems = GemsOf(base, diff < lists.size() ? lists[diff] : 0);
    const int note = model::RollNote(
        static_cast<int>(gems.count),
        [&](int i) { return static_cast<int32_t>(REX_LOAD_U32(gems.At(i) + kGem_Tick)); }, tick);
    if (note >= 0) ctx.r3.u64 = REX_LOAD_U32(gems.At(note) + kGem_Slots);
}

// bool SongData::GetTrillSlotsAtTick(int track, int tick, std::pair<int, int>&)
// const, and TrillStartsAt(int track, int tick, int& end): no trills on two lanes
extern "C" REX_FUNC(SongData__GetTrillSlotsAtTick)
{
    if (TwoLaneTrack(ctx.r3.u32, ctx.r4.s32)) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__SongData__GetTrillSlotsAtTick(ctx, base);
}

extern "C" REX_FUNC(SongData__TrillStartsAt)
{
    if (TwoLaneTrack(ctx.r3.u32, ctx.r4.s32)) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__SongData__TrillStartsAt(ctx, base);
}
