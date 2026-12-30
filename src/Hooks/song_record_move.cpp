#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"

// Building the Music Library's list of songs. SongSortMgr::BuildFilteredSongList
// makes each song's SongRecord on its stack, copies that twice on its way into
// the list, then destroys the ones on its stack. Copying a record copies its
// map of the instruments' rank tiers node by node, so a list of 5,200 songs
// took and gave back 140,000 pieces of memory, in the one frame a downloaded
// song comes in. Here a record on that function's stack gives its map to its
// copy, as nothing reads it again.

extern "C" void __imp__SongSortMgr__BuildFilteredSongList(PPCContext& ctx, uint8_t* base);

namespace {

// BuildFilteredSongList's stack frame, where its records are
constexpr uint32_t kFrameSize = 1040;

// STLport's _Rb_tree: the header node {color, parent (the root), left (the
// first node), right (the last)}, the node count and the comparison
constexpr uint32_t kTree_Parent = 4;
constexpr uint32_t kTree_Left = 8;
constexpr uint32_t kTree_Right = 12;
constexpr uint32_t kTree_Count = 16;
constexpr uint32_t kTree_Compare = 20;

// BuildFilteredSongList's stack pointer on this thread while it runs, else 0
thread_local uint32_t t_sp = 0;

}  // namespace

extern "C" REX_FUNC(SongSortMgr__BuildFilteredSongList)
{
    t_sp = ctx.r1.u32;
    __imp__SongSortMgr__BuildFilteredSongList(ctx, base);
    t_sp = 0;
}

// _Rb_tree<Symbol, pair<Symbol, int>>::_Rb_tree(this, const _Rb_tree& from),
// SongRecord's copy of its rank tiers
#define SONG_RECORD_TIERS_COPY \
    stlpmtx_std__Rb_tree_Symbol_stlpmtx_std_less_Symbol_stlpmtx_std_pair_Symbol_int_stlpmtx_std_Select1st_stlpmtx_std_pair_S_82597C28
#define CONCAT_(a, b) a##b
#define CONCAT(a, b) CONCAT_(a, b)

extern "C" void CONCAT(__imp__, SONG_RECORD_TIERS_COPY)(PPCContext& ctx, uint8_t* base);

extern "C" REX_FUNC(SONG_RECORD_TIERS_COPY)
{
    const uint32_t to = ctx.r3.u32, from = ctx.r4.u32;
    const uint32_t root = REX_LOAD_U32(from + kTree_Parent);
    if (!t_sp || from < t_sp - kFrameSize || from >= t_sp || !root) {
        CONCAT(__imp__, SONG_RECORD_TIERS_COPY)(ctx, base);
        return;
    }
    REX_STORE_U32(to, 0);
    REX_STORE_U32(to + kTree_Parent, root);
    REX_STORE_U32(to + kTree_Left, REX_LOAD_U32(from + kTree_Left));
    REX_STORE_U32(to + kTree_Right, REX_LOAD_U32(from + kTree_Right));
    REX_STORE_U32(to + kTree_Count, REX_LOAD_U32(from + kTree_Count));
    REX_STORE_U8(to + kTree_Compare, REX_LOAD_U8(from + kTree_Compare));
    REX_STORE_U32(root + kTree_Parent, to);
    // an empty tree, for the destructor
    REX_STORE_U32(from + kTree_Parent, 0);
    REX_STORE_U32(from + kTree_Left, from);
    REX_STORE_U32(from + kTree_Right, from);
    REX_STORE_U32(from + kTree_Count, 0);
}
