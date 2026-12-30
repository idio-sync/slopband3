#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>
#include "generated/band3_init.h"
#include "src/sdk_compat/kernel.h"

// The memory of the Music Library's list. SongSort::BuildSongTree makes a node
// and a comparison for each song, and deletes the ones from before. They came
// from the far end of the main heap, where making or freeing anything goes
// through all of the heap's free blocks (some 240 of them), so for 5,200 songs
// that was 50 ms of one frame, each time a downloaded song came in or the
// songs were sorted another way. Here they come from a block of their own,
// outside the game's heaps.

extern "C" void __imp__SongSort__BuildSongTree(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__operator_new(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__rb3_MemFree(PPCContext& ctx, uint8_t* base);

namespace {

// a song takes 96 bytes, so this has room for 21,000; past it the main heap
// has the rest
constexpr uint32_t kBlockSize = 2 << 20;
constexpr uint32_t kStep = 16;  // sizes are rounded up to it, and pieces aligned to it
constexpr uint32_t kMaxPiece = 128;

// the block's address, once there is one: read by every free, on any thread
std::atomic<uint32_t> g_block{0};

std::mutex g_mutex;
bool g_tried = false;
uint32_t g_used = 0;  // of the block, from its start
std::vector<uint8_t> g_steps(kBlockSize / kStep);  // a piece's size, by where it starts
std::array<std::vector<uint32_t>, kMaxPiece / kStep + 1> g_free;  // freed pieces, by size

// BuildSongTree running on this thread
thread_local bool t_building = false;

// 0 when there's no room
uint32_t Take(uint32_t size) {
    const uint32_t steps = (size + kStep - 1) / kStep;
    std::lock_guard lock(g_mutex);
    if (!g_tried) {
        g_tried = true;
        auto* heap = band3::sdk::SystemHeap();
        const uint32_t block = heap ? heap->SystemHeapAlloc(kBlockSize) : 0;
        if (!block) REXLOG_WARN("Music Library: no memory outside the game's heaps for its list");
        g_block = block;
    }
    if (!g_block) return 0;
    if (auto& freed = g_free[steps]; !freed.empty()) {
        const uint32_t piece = freed.back();
        freed.pop_back();
        return piece;
    }
    if (kBlockSize - g_used < steps * kStep) return 0;
    const uint32_t piece = g_block + g_used;
    g_steps[g_used / kStep] = uint8_t(steps);
    g_used += steps * kStep;
    return piece;
}

}  // namespace

extern "C" REX_FUNC(SongSort__BuildSongTree)
{
    t_building = true;
    __imp__SongSort__BuildSongTree(ctx, base);
    t_building = false;
}

// operator new(uint size)
extern "C" REX_FUNC(operator_new)
{
    if (t_building && ctx.r3.u32 && ctx.r3.u32 <= kMaxPiece) {
        if (const uint32_t piece = Take(ctx.r3.u32)) {
            ctx.r3.u64 = piece;
            return;
        }
    }
    __imp__operator_new(ctx, base);
}

// MemFree(void*), which operator delete is too
extern "C" REX_FUNC(rb3_MemFree)
{
    const uint32_t block = g_block.load(std::memory_order_relaxed);
    const uint32_t offset = ctx.r3.u32 - block;
    if (!block || offset >= kBlockSize) {
        __imp__rb3_MemFree(ctx, base);
        return;
    }
    std::lock_guard lock(g_mutex);
    g_free[g_steps[offset / kStep]].push_back(ctx.r3.u32);
}
