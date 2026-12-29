// What a save of the song cache takes from the main heap. RB3 saves it at the
// start, and in the Music Library after every refresh that found new songs, so
// a dozen songs downloaded there one by one save it as often. On 2026-12-23
// that ran the heap out, and RB3 hung reading the null block it got.
//
// SongMgr::SaveWrite takes far more than the cache itself, two ways:
//
// - It never frees the buffer it gives CacheXbox::WriteAsync, the whole cache
//   (4.6 MB for 5200 songs), so every save leaks one. Its buffer comes from
//   outside the game's heaps here, and goes back once the cache's worker has
//   written it (CacheXbox::ThreadWrite, song_cache.cpp) or if the write is
//   refused.
//
// - It first asks SongMgr::GetCachedSongInfoSize how big the cache will be,
//   which writes all of it into a MemStream only to read the stream's length.
//   The stream's buffer doubles as it fills, each beside the one it replaces,
//   so a cache over 4 MB needs 8 MB in one piece with 4 MB still held. Nothing
//   is stored here while it's measured: the stream only counts.

#include "song_cache_memory.h"

#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <mutex>
#include <set>

#include "heap_report.h"
#include "src/sdk_compat/kernel.h"

extern "C" void __imp__SongMgr__GetCachedSongInfoSize(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MemStream__WriteImpl(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MemAllocTemp(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CacheXbox__WriteAsync(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandSongMgr__ContentDone(PPCContext& ctx, uint8_t* base);

namespace {

// GetCachedSongInfoSize's MemStream, 64 bytes below its caller's stack pointer
// (its frame is 160 bytes, the stream at 96)
constexpr uint32_t kMeasuredBelowSp = 64;
// MemStream's position, which is its length too while it's only written
constexpr uint32_t kMemStream_Pos = 0x10;
// SongMgr::SaveWrite's call of MemAllocTemp for its buffer, by return address
constexpr uint32_t kSaveWriteAllocReturn = 0x827A8D74;
// CacheXbox: the buffer ThreadWrite writes
constexpr uint32_t kCache_WriteBuffer = 0x160;

// the stream being measured on this thread, 0 when none is
thread_local uint32_t t_measured = 0;

std::mutex g_mutex;
std::set<uint32_t> g_save_buffers;  // SaveWrite's, not freed yet

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

}

namespace band3::song_cache {

uint32_t WriteBuffer(uint8_t* base, uint32_t cache) {
    return Load32(base, cache + kCache_WriteBuffer);
}

void FreeSaveBuffer(uint32_t buffer) {
    {
        std::lock_guard lock(g_mutex);
        if (!g_save_buffers.erase(buffer)) return;
    }
    if (auto* heap = band3::sdk::SystemHeap()) heap->SystemHeapFree(buffer);
}

}

// SongMgr::GetCachedSongInfoSize(SongMgr*) -> int
extern "C" REX_FUNC(SongMgr__GetCachedSongInfoSize)
{
    t_measured = ctx.r1.u32 - kMeasuredBelowSp;
    __imp__SongMgr__GetCachedSongInfoSize(ctx, base);
    t_measured = 0;
}

// MemStream::WriteImpl(MemStream*, const void* data, int bytes)
extern "C" REX_FUNC(MemStream__WriteImpl)
{
    if (t_measured && ctx.r3.u32 == t_measured) {
        auto* pos = rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, t_measured + kMemStream_Pos);
        *pos = *pos + ctx.r5.u32;
        return;
    }
    __imp__MemStream__WriteImpl(ctx, base);
}

// MemAllocTemp(int bytes, int align) -> void*
extern "C" REX_FUNC(MemAllocTemp)
{
    if (ctx.lr == kSaveWriteAllocReturn && ctx.r3.s32 > 0) {
        auto* heap = band3::sdk::SystemHeap();
        if (const uint32_t buffer = heap ? heap->SystemHeapAlloc(ctx.r3.u32) : 0) {
            std::lock_guard lock(g_mutex);
            g_save_buffers.insert(buffer);
            ctx.r3.u64 = buffer;
            return;
        }
        REXLOG_WARN("Song cache: no room for {} bytes outside the game's heaps to save it from; "
                    "taking them from the main heap", ctx.r3.u32);
    }
    __imp__MemAllocTemp(ctx, base);
}

// CacheXbox::WriteAsync(CacheXbox*, const char* file, void* data, uint size,
// Hmx::Object* callback) -> bool, false when it won't write
extern "C" REX_FUNC(CacheXbox__WriteAsync)
{
    const uint32_t buffer = ctx.r5.u32;
    __imp__CacheXbox__WriteAsync(ctx, base);
    if (!(ctx.r3.u32 & 0xFF)) band3::song_cache::FreeSaveBuffer(buffer);
}

// BandSongMgr::ContentDone(BandSongMgr*): the game has gone through its content
// again, at the start and as songs are added, so a log shows whether a library
// growing over a session leaves the main heap room.
extern "C" REX_FUNC(BandSongMgr__ContentDone)
{
    __imp__BandSongMgr__ContentDone(ctx, base);
    band3::heap_report::LogHeaps(ctx, base, "songs refreshed");
}
