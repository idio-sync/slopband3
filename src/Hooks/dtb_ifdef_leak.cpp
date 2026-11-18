// A .dtb's nodes in a false #ifdef/#ifndef branch are leaked on every load.
//
// DataArray::Load loads each node into the next slot, then checks the
// #ifdef stack: a node in a false branch is dropped by counting the array one
// shorter and loading the next node into the same slot, over it, without
// releasing it. An array dropped that way loads its own nodes while the
// branch is still false, so they're all dropped too: what's left is an empty
// DataArray with one ref that nothing points to, for every array in the
// branch. (The last node dropped isn't loaded over; the Resize that ends the
// load releases it.)
//
// So every read of a file with false branches leaks: Rock Band 3 Deluxe's
// music-video reader reads the disc's songs/songs.dta with read_file at every
// song's start, and its #ifndef COMMON_*_SONG_DATA blocks are false from the
// second read on (the macros are defined by then), 445 arrays a read, about
// 7 KB of the small-object pool a song (2026-10-28).
//
// fix_ifdef_leak (on by default) releases what's in the slot when
// DataArray::Load loads a node over it. In that loop a slot holds a counted
// value only when it's the node just dropped: fresh slots are zero (Resize),
// and #define, #autorun and the ifdef directives leave a symbol there.

#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <cstdint>

#include "src/settings.h"

extern "C" void __imp__DataNode__Load(PPCContext& ctx, uint8_t* base);
extern "C" void DataArray__Release(PPCContext& ctx, uint8_t* base);

namespace {

// DataArray::Load's call of DataNode::Load for each node, by return address
constexpr uint32_t kLoadNodeReturn = 0x8274D4FC;
// a DataNode holds a counted DataArray (an array, command, string, property
// or glob) when its type has this bit, as ~DataNode tests
constexpr uint32_t kCountedType = 0x10;

}

// DataNode::Load(DataNode* this, BinStream&): the node's value at +0, its
// type at +4
extern "C" REX_FUNC(DataNode__Load)
{
    if (ctx.lr == kLoadNodeReturn && REXCVAR_GET(fix_ifdef_leak)) {
        const uint32_t node = ctx.r3.u32;
        auto* value = rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, node);
        auto* type = rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, node + 4);
        if ((*type & kCountedType) && *value) {
            PPCContext release = ctx;
            release.r3.u64 = *value;
            DataArray__Release(release, base);
            *value = 0;
            *type = 0;
        }
    }
    __imp__DataNode__Load(ctx, base);
}
