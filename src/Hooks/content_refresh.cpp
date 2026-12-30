#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "generated/band3_init.h"
#include "src/Content/live_content.h"
#include "src/Input/song_state.h"

// Taking in the song packages in more than one step a frame.
//
// SystemPoll calls XboxContentMgr::PollRefresh once a frame, and each call does
// at most one thing for one package: lists it, starts or finishes opening it,
// starts or finishes reading a song list in it, or closes it. That's about 12
// frames for a new package and one or two for a known one, so 1,700 packages
// took over five minutes at 60 fps with next to nothing to do in any of the
// frames. Here it's called again until the frame's share of time is gone, with
// what it waits for polled before each call as SystemPoll has it:
// ThreadCallPoll, which hands over a song list once a thread has parsed it, and
// LoadMgr::Poll, which reads the files.
//
// The packages still to be opened are opened ahead, several at once
// (live_content.h): the game opens one after another.
//
// (ContentMgr's states and lists are rb3-xenon's, os/ContentMgr.h.)

extern "C" void __imp__XboxContentMgr__PollRefresh(PPCContext& ctx, uint8_t* base);
REX_EXTERN(ContentMgr__RefreshInProgress);
REX_EXTERN(LoadMgr__Poll);
REX_EXTERN(ThreadCallPoll);

namespace {

constexpr uint32_t kTheLoadMgr = 0x82E06E38;

// ContentMgr: its state, and its list of Content (STLport's: each node its next,
// its previous and the Content; the list itself is the end)
constexpr uint32_t kContentMgr_State = 0x28;
constexpr uint32_t kContentMgr_Contents = 0x34;
constexpr uint32_t kNode_Content = 8;
constexpr uint32_t kStateMounting = 3;  // up to six at a time, then their files are read
// XboxContent: its package's file name (its content ID), and its state
constexpr uint32_t kXboxContent_FileName = 0x110;
constexpr size_t kFileNameSize = 42;
constexpr uint32_t kXboxContent_State = 0x160;
constexpr uint32_t kNeedsMounting = 1;

// how much of a frame goes to it: half of one at 60 fps, so the loading panel
// still moves
constexpr std::chrono::milliseconds kFrameShare{8};

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

bool Refreshing(PPCContext& ctx, uint8_t* base, uint32_t content_mgr) {
    ctx.r3.u64 = content_mgr;
    ContentMgr__RefreshInProgress(ctx, base);
    return ctx.r3.u32 & 0xFF;
}

// the first packages the game still has to open, in the order it opens them
std::vector<std::string> NextToOpen(uint8_t* base, uint32_t content_mgr) {
    std::vector<std::string> names;
    const uint32_t end = content_mgr + kContentMgr_Contents;
    for (uint32_t node = Load32(base, end); node && node != end && names.size() < band3::content::kOpenAhead;
         node = Load32(base, node)) {
        const uint32_t content = Load32(base, node + kNode_Content);
        if (Load32(base, content + kXboxContent_State) != kNeedsMounting) continue;
        const char* name = reinterpret_cast<const char*>(base + content + kXboxContent_FileName);
        names.emplace_back(name, strnlen(name, kFileNameSize));
    }
    return names;
}

}  // namespace

extern "C" REX_FUNC(XboxContentMgr__PollRefresh)
{
    using Clock = std::chrono::steady_clock;
    const uint32_t content_mgr = ctx.r3.u32;
    const Clock::time_point end = Clock::now() + kFrameShare;
    const bool in_song = band3::input::SongBeingPlayed();
    // the game's thread alone calls this
    static bool opening_ahead = false;
    auto step = [&] {
        const uint32_t before = Load32(base, content_mgr + kContentMgr_State);
        ctx.r3.u64 = content_mgr;
        __imp__XboxContentMgr__PollRefresh(ctx, base);
        // about to open the next six
        if (!in_song && before != kStateMounting && Load32(base, content_mgr + kContentMgr_State) == kStateMounting) {
            const std::vector<std::string> next = NextToOpen(base, content_mgr);
            band3::content::OpenPackagesAhead(next);
            opening_ahead |= !next.empty();
        }
    };
    step();
    // a song needs its frames more
    while (!in_song && Refreshing(ctx, base, content_mgr) && Clock::now() < end) {
        // a package is opened, and its files read and parsed, on other threads
        std::this_thread::yield();
        ThreadCallPoll(ctx, base);
        ctx.r3.u64 = kTheLoadMgr;
        LoadMgr__Poll(ctx, base);
        step();
    }
    if (opening_ahead && !Refreshing(ctx, base, content_mgr)) {
        band3::content::ForgetPackagesAhead();
        opening_ahead = false;
    }
}
