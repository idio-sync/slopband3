#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <chrono>
#include <cstdint>
#include <thread>
#include "generated/band3_init.h"
#include "src/Input/song_state.h"

// Taking in the song packages in more than one step a frame.
//
// SystemPoll calls XboxContentMgr::PollRefresh once a frame, and each call does
// at most one thing for one package: starts or finishes opening it, starts or
// finishes reading a song list in it, or closes it. That's about 12 frames a
// package, so 1,700 packages took over five minutes at 60 fps with next to
// nothing to do in any of the frames. Here it's called again until the frame's
// share of time is gone, with LoadMgr::Poll before each call as SystemPoll has
// it, since that reads the files. (ContentMgr's states are rb3-xenon's,
// os/ContentMgr.h.)

extern "C" void __imp__XboxContentMgr__PollRefresh(PPCContext& ctx, uint8_t* base);
REX_EXTERN(ContentMgr__RefreshInProgress);
REX_EXTERN(LoadMgr__Poll);

namespace {

constexpr uint32_t kTheLoadMgr = 0x82E06E38;

// how much of a frame goes to it: half of one at 60 fps, so the loading panel
// still moves
constexpr std::chrono::milliseconds kFrameShare{8};

bool Refreshing(PPCContext& ctx, uint8_t* base, uint32_t content_mgr) {
    ctx.r3.u64 = content_mgr;
    ContentMgr__RefreshInProgress(ctx, base);
    return ctx.r3.u32 & 0xFF;
}

}  // namespace

extern "C" REX_FUNC(XboxContentMgr__PollRefresh)
{
    using Clock = std::chrono::steady_clock;
    const uint32_t content_mgr = ctx.r3.u32;
    const Clock::time_point end = Clock::now() + kFrameShare;
    __imp__XboxContentMgr__PollRefresh(ctx, base);
    // a song needs its frames more
    if (band3::input::SongBeingPlayed()) return;
    while (Refreshing(ctx, base, content_mgr) && Clock::now() < end) {
        // a package is opened, and its files read, on other threads
        std::this_thread::yield();
        ctx.r3.u64 = kTheLoadMgr;
        LoadMgr__Poll(ctx, base);
        ctx.r3.u64 = content_mgr;
        __imp__XboxContentMgr__PollRefresh(ctx, base);
    }
}
