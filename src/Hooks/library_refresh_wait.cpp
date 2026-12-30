#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <chrono>
#include <cstdint>
#include "generated/band3_init.h"
#include "quiet_wait.h"
#include "src/Input/last_press.h"

// Bringing in songs added while the Music Library is open. The library starts
// it as soon as it's told of them, and making its list again freezes the
// picture for a moment (some 170 ms with 5,200 songs). So it waits here until
// nobody has pressed anything for a second (quiet_wait.h).
//
// Only the library's own request waits: the game's others, on the way into the
// library and after a song, come behind a loading screen. The library makes it
// again as it's polled, so nothing starts once it's closed, when a song may be
// playing; the game still knows there's something new (StartRefresh does
// nothing otherwise), and takes it in the next time it looks.

extern "C" void __imp__XboxContentMgr__StartRefresh(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MusicLibraryStore__Poll(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kTheContentMgr = 0x82C71A14;  // ContentMgr* TheContentMgr
// MusicLibraryStore::OnMsg's call of StartRefresh, by return address
constexpr uint32_t kLibraryStartReturn = 0x825BD22C;

// the game's thread alone uses it
band3::QuietWait g_wait;

}  // namespace

// XboxContentMgr::StartRefresh(this)
extern "C" REX_FUNC(XboxContentMgr__StartRefresh)
{
    if (ctx.lr == kLibraryStartReturn &&
        !g_wait.Ask(std::chrono::steady_clock::now(), band3::input::LastPress())) {
        return;
    }
    g_wait.Clear();
    __imp__XboxContentMgr__StartRefresh(ctx, base);
}

// MusicLibraryStore::Poll(this), each frame the library is open
extern "C" REX_FUNC(MusicLibraryStore__Poll)
{
    if (g_wait.Due(std::chrono::steady_clock::now(), band3::input::LastPress())) {
        g_wait.Clear();
        const uint64_t store = ctx.r3.u64;
        ctx.r3.u64 = REX_LOAD_U32(kTheContentMgr);
        __imp__XboxContentMgr__StartRefresh(ctx, base);
        ctx.r3.u64 = store;
    }
    __imp__MusicLibraryStore__Poll(ctx, base);
}
