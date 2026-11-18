#include "heap_report.h"
#include "heap_track.h"
#include <format>
#include <rex/ppc/hook.h>
#include <rex/kernel/heap.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>
#include "src/Game/heap_report.h"

// The game's heaps are RB3's MemHeap ones, a table of Heap structs sized by
// mem.dta (and main_heap_size/char_heap_size, src/Hooks/memory.cpp). Addresses
// are TU5's, from MemNumHeaps, MemHeapName, MemHeapSize and MemHeap::Alloc in
// generated/.

extern "C" void __imp__MakeString_char_Ptr_int_int_int_int_int(PPCContext& ctx, uint8_t* base);
REX_EXTERN(MemFreeBlockStats);

namespace {

constexpr uint32_t kNumHeaps = 0x82E06DFC;  // int, MemNumHeaps'
constexpr uint32_t kHeaps = 0x82E06BA8;     // Heap[]
constexpr uint32_t kHeapStride = 36;
constexpr uint32_t kHeap_Name = 0x8;        // const char*
constexpr uint32_t kHeap_SizeWords = 0xC;   // int, in 4-byte words
constexpr int32_t kMaxHeaps = 16;

// MemHeap::Alloc's message when no free block is big enough:
// "Allocation failure, heap \"%s\", want %d bytes\n   lFrags=  %8d\n   rFrags=
// %8d\n   Biggest Block=%8d\n   Free Bytes=   %8d\n"
constexpr uint32_t kAllocFailureFormat = 0x82117460;

// RB3's count of the bytes XMemAlloc (physical or allocator 140), PhysicalAlloc
// and PhysicalAllocTracked hold outside its heaps; their frees take it back
constexpr uint32_t kXMemBytes = 0x82CBC63C;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : "";
}

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

uint64_t GuestHeapSize(uint8_t* base, int32_t heap) {
    return uint64_t(Load32(base, kHeaps + heap * kHeapStride + kHeap_SizeWords)) * 4;
}

int32_t NumHeaps(uint8_t* base) {
    return std::clamp(static_cast<int32_t>(Load32(base, kNumHeaps)), 0, kMaxHeaps);
}

}

namespace band3::heap_report {

void LogSystem(uint8_t* base, const char* when);

void LogHeaps(PPCContext& ctx, uint8_t* base, const char* when) {
    std::vector<HeapStats> heaps;
    // MemFreeBlockStats(int heap, int& largest_index, int& after, int& free,
    // int& largest), under the heaps' lock; its answers below this frame
    const uint32_t out = ctx.r1.u32 - 0x40;
    for (int32_t i = 0; i < NumHeaps(base); i++) {
        PPCContext call = CallContext(ctx, 0x100);
        call.r3.u64 = static_cast<uint32_t>(i);
        call.r4.u64 = out;
        call.r5.u64 = out + 4;
        call.r6.u64 = out + 8;
        call.r7.u64 = out + 12;
        MemFreeBlockStats(call, base);
        const auto index = static_cast<int32_t>(Load32(base, out));
        const auto after = static_cast<int32_t>(Load32(base, out + 4));
        heaps.push_back({
            .name = GuestStr(base, Load32(base, kHeaps + i * kHeapStride + kHeap_Name)),
            .size = GuestHeapSize(base, i),
            .free = Load32(base, out + 8),
            .largest = Load32(base, out + 12),
            .blocks = int64_t(index) + 1 + after,
        });
    }
    REXLOG_INFO("Memory ({}): {}", when, Describe(heaps));
    LogSystem(base, when);
    band3::heap_track::Dump(base, when);
}

// Memory outside RB3's heaps, which a console has 512 MB of in all: what RB3
// itself counts at XMemAlloc/PhysicalAlloc (bytes it took past its heaps), the
// SDK's CRT heap (RtlAllocateHeap; the MemHeaps' own blocks are in it too) and
// the guest's pages by address range, physical ones (textures, vertex and
// audio buffers) last. Growth here over a long session is what a bigger
// main/char heap leaves less room for.
void LogSystem(uint8_t* base, const char* when) {
    auto* memory = band3::sdk::AddressSpace();
    std::string pages;
    struct Range {
        const char* name;
        uint32_t address;
    };
    static constexpr Range kRanges[] = {
        {"v0", 0x00010000}, {"v4", 0x40000000}, {"v8", 0x80000000}, {"v9", 0x90000000},
        {"pA", 0xA0000000}, {"pC", 0xC0000000}, {"pE", 0xE0000000},
    };
    // the heaps are reachable only from a guest thread (sdk_compat/kernel.h)
    for (const auto& range : memory ? std::span(kRanges) : std::span<const Range>()) {
        const rex::kernel::BaseHeap* heap = memory->LookupHeap(range.address);
        if (!heap) continue;
        pages += std::format(" {} {}", range.name,
                             Bytes(uint64_t(heap->GetReservedPageCount()) * heap->GetPageSize()));
    }
    if (auto* physical = memory ? memory->GetPhysicalHeap() : nullptr)
        pages += std::format(", physical {}",
                             Bytes(uint64_t(physical->GetReservedPageCount()) * physical->GetPageSize()));
    // rexglue v0.11 keeps the shim heap's (RtlAllocateHeap's) use to itself; its
    // size is a setting
    REXLOG_INFO("System memory ({}): RB3's XMem/physical {}; shim heap {} MB; pages{}", when,
                Bytes(Load32(base, kXMemBytes)), rex::cvar::GetFlagByName("heap_size_mb"), pages);
}

}

// MakeString(const char*, ...) with five ints: MemHeap::Alloc's failure message
// says which heap ran out and how full it is. RB3 then goes on with the null
// block it got and crashes reading it, so it's said plainly first.
extern "C" REX_FUNC(MakeString_char_Ptr_int_int_int_int_int)
{
    if (ctx.r3.u32 == kAllocFailureFormat) {
        const std::string_view name = GuestStr(base, ctx.r4.u32);
        uint64_t size = 0;
        for (int32_t i = 0; i < NumHeaps(base); i++) {
            if (Load32(base, kHeaps + i * kHeapStride + kHeap_Name) == ctx.r4.u32) {
                size = GuestHeapSize(base, i);
                break;
            }
        }
        REXLOG_ERROR("{}", band3::heap_report::AllocFailure(
                               name, ctx.r5.u32, ctx.r6.s32, ctx.r7.s32, ctx.r8.u32,
                               ctx.r9.u32, size));
    }
    __imp__MakeString_char_Ptr_int_int_int_int_int(ctx, base);
}
