// The script command {array X} leaks X's copy when X is an array.
//
// DataNewArray (RB3's handler for `array`) does
//
//   DataArrayPtr ptr;                  // a new empty array, 1 ref
//   ptr = X->Clone(true, false, 0);    // the clone comes with 1 ref; = adds 1: 2
//   return ptr;                        // the DataNode adds 1 (3), ~ptr drops 1 (2)
//
// so the copy ends up with 2 refs and only the returned DataNode to drop one:
// it and every array nested in it stay in the heap for good. {array N} (a
// size) doesn't: the empty array's 1 ref is the DataNode's. Stock RB3 hardly
// calls {array X}; Rock Band 3 Deluxe calls it all the time (its lyric and
// overdrive MIDI parsers once per syllable and phrase, its settings saver once
// per setting it writes, over the whole list so far), about 150-200 KB a song
// into the small-object pool and main, which is what runs a 360 out of main
// heap after a few hours (2026-10-28).
//
// fix_array_leak (on by default) drops the extra ref. Over 8 songs at 5x with
// Deluxe it took the pool's growth from 123 to 29 KB a song and everything's
// from 248 to 125, with no crash; Tour, the trainers, karaoke and online
// weren't played with it yet. If a script turns out to have relied on the
// leak (kept a DataArray* it didn't count), turning it off brings it back.

#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <cstdint>

#include "src/settings.h"

extern "C" void __imp__DataNewArray(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kDataArray = 16;  // DataNode's type for an array

}

// DataNode DataNewArray(DataArray* command): r3 is the DataNode it returns,
// its value at +0 and its type at +4; a DataArray's refs are at +10
extern "C" REX_FUNC(DataNewArray)
{
    __imp__DataNewArray(ctx, base);
    if (!REXCVAR_GET(fix_array_leak)) return;
    const uint32_t node = ctx.r3.u32;
    if (*rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, node + 4) != kDataArray) return;
    const uint32_t array = *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, node);
    auto* refs = rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, array + 10);
    // the clone's 2 (the size path's array has the 1 it should)
    if (*refs == 2) *refs = 1;
}
