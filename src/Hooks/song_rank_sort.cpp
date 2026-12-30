#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "generated/band3_init.h"

// Sorting the songs by rank. Whenever the game has gone through its content,
// at the start and as songs are added, BandSongMgr::ContentDone sorts all of
// them by their rank on each of nine instruments. Its comparison looks both
// songs' ranks up, 150,000 lookups a sort for 5,200 songs, so the nine took
// 220 ms of one frame, which froze the Music Library when a downloaded song
// came in. Here each rank is looked up once.
//
// Songs of the same rank go by ID, so there's only the one order.

extern "C" void __imp__stlpmtx_std__sort_int_Ptr_SongRankCmp(PPCContext& ctx, uint8_t* base);
REX_EXTERN(BandSongMetadata__Rank);

namespace {

constexpr uint32_t kSongMgr_Data = 0x40;  // in its vtable: SongMgr::Data(int id) -> SongMetadata*

struct RankedSong {
    double rank;
    int32_t id;
};

}  // namespace

// stlpmtx_std::sort<int*, SongRankCmp>(int* first, int* last, SongRankCmp by):
// `by` is the song manager and the instrument's Symbol, in one register
extern "C" REX_FUNC(stlpmtx_std__sort_int_Ptr_SongRankCmp)
{
    const uint32_t first = ctx.r3.u32, last = ctx.r4.u32;
    const uint32_t song_mgr = uint32_t(ctx.r5.u64 >> 32), instrument = ctx.r5.u32;
    const PPCContext called = ctx;
    std::vector<RankedSong> songs;
    songs.reserve((last - first) / 4);
    for (uint32_t at = first; at != last; at += 4) {
        const int32_t id = int32_t(REX_LOAD_U32(at));
        ctx.r3.u64 = song_mgr;
        ctx.r4.s64 = id;
        REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(song_mgr) + kSongMgr_Data));
        ctx.r4.u64 = instrument;
        BandSongMetadata__Rank(ctx, base);
        songs.push_back({ctx.f1.f64, id});
    }
    // no order to give one: the game's own sort does what it does
    if (std::ranges::any_of(songs, [](const RankedSong& s) { return std::isnan(s.rank); })) {
        ctx = called;
        __imp__stlpmtx_std__sort_int_Ptr_SongRankCmp(ctx, base);
        return;
    }
    std::ranges::sort(songs, [](const RankedSong& a, const RankedSong& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.id < b.id;
    });
    uint32_t at = first;
    for (const RankedSong& song : songs) {
        REX_STORE_U32(at, uint32_t(song.id));
        at += 4;
    }
}
