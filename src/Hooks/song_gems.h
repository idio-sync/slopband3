#pragma once

#include <cstdint>
#include <vector>
#include "generated/band3_init.h"

// A loaded song's notes in Rock Band 3's memory, for the hooks that change them
// (two_lanes.cpp, blitz.cpp). rb3-xenon: src/system/beatmatch (SongData.h,
// GameGemDB.h, GameGem.h).

namespace band3::song_gems {

// SongData: mTrackDifficulties (vector<int>) +80, mGemDBs (a GameGemDB* per
// track) +176; GameGemDB: vector<GameGemList*> +0, one per difficulty
constexpr uint32_t kSongData_TrackDifficulties = 80;
constexpr uint32_t kSongData_GemDBs = 176;
// GameGemList: std::vector<GameGem> at +4
constexpr uint32_t kGemList_Begin = 4;
constexpr uint32_t kGemList_End = 8;
// GameGem, 68 bytes
constexpr uint32_t kGemSize = 68;
constexpr uint32_t kGem_Ms = 0;             // float
constexpr uint32_t kGem_Tick = 4;           // int
constexpr uint32_t kGem_DurationMs = 8;     // unsigned short
constexpr uint32_t kGem_DurationTicks = 10;  // unsigned short
constexpr uint32_t kGem_Slots = 0xC;        // a bit per lane
constexpr uint32_t kGem_Flags = 0x10;
constexpr uint8_t kGemNoStrum = 0x40;   // a HOPO (mForceStrum, as rb3-xenon names it)
constexpr uint8_t kGemNoSustain = 0x20;  // mIgnoreDuration
constexpr uint8_t kGemCymbal = 0x10;
// the players who may play it (0 everyone), or the mark of a Big Rock Ending's
// notes (SongDB::DisableCodaGems)
constexpr uint32_t kGem_Players = 0x11;
constexpr uint8_t kGemPlayersCoda = 0x80;
constexpr uint32_t kGem_Mark = 0x38;  // open_tap_model.h's

// a context for calling the game from a hook: a stack below the hooked frame
inline PPCContext CallContext(const PPCContext& ctx) {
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
inline Gems GemsOf(uint8_t* base, uint32_t list) {
    if (!list) return {};
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const uint32_t end = REX_LOAD_U32(list + kGemList_End);
    return end > begin ? Gems{begin, (end - begin) / kGemSize} : Gems{};
}

// where a track's GameGemList* for each difficulty is kept
inline std::vector<uint32_t> TrackListSlots(uint8_t* base, uint32_t song_data, int32_t track) {
    std::vector<uint32_t> slots;
    const uint32_t dbs = REX_LOAD_U32(song_data + kSongData_GemDBs);
    const uint32_t count = (REX_LOAD_U32(song_data + kSongData_GemDBs + 4) - dbs) / 4;
    if (track < 0 || static_cast<uint32_t>(track) >= count) return slots;
    const uint32_t db = REX_LOAD_U32(dbs + track * 4);
    if (!db) return slots;
    const uint32_t end = REX_LOAD_U32(db + 4);
    for (uint32_t l = REX_LOAD_U32(db); l < end; l += 4) slots.push_back(l);
    return slots;
}

// a track's GameGemList for each difficulty
inline std::vector<uint32_t> TrackLists(uint8_t* base, uint32_t song_data, int32_t track) {
    std::vector<uint32_t> lists = TrackListSlots(base, song_data, track);
    for (uint32_t& list : lists) list = REX_LOAD_U32(list);
    return lists;
}

}  // namespace band3::song_gems
