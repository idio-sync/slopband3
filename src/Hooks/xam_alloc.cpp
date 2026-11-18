// XamAlloc's title-workspace allocations, served from the title's system heap.
//
// rexglue v0.11 takes XamAlloc (flags 0 or 0x10000000) from a "title workspace"
// it sets up per title; for Rock Band 3 the call crashes inside rexxam.dll (a
// read of address 8) the first time the game uses it: InitAsyncMessage, when
// its content refresh starts after Start is pressed (docs/port/rexglue-0.11.md,
// Milestone B). band3 hands those to the system heap instead, as v0.10's XAM
// did, and frees what it handed out; the XAM heap (0x04000000) and anything
// else stay the SDK's.

#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_set>

#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>

#include "generated/band3_init.h"
#include "src/sdk_compat/kernel.h"
#include "src/sdk_export.h"

namespace {

constexpr uint32_t kXamAllocSystem = 0x04000000;
constexpr uint32_t kXamAllocNoZero = 0x00100000;
constexpr uint32_t kInvalidArg = 0x80070057;   // E_INVALIDARG
constexpr uint32_t kOutOfMemory = 0x8007000E;  // E_OUTOFMEMORY

std::mutex g_mutex;
std::unordered_set<uint32_t> g_ours;  // what band3 handed out

}  // namespace

// XamAlloc(flags, size, out_ptr)
extern "C" REX_FUNC(__imp__XamAlloc) {
    const uint32_t flags = ctx.r3.u32, size = ctx.r4.u32, out = ctx.r5.u32;
    if (flags & kXamAllocSystem) {
        static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XamAlloc");
        if (sdk) sdk(ctx, base);
        return;
    }
    if (!out) {
        ctx.r3.u64 = kInvalidArg;
        return;
    }
    rex::kernel::ISystemHeap* heap = band3::sdk::SystemHeap();
    const uint32_t address = heap ? heap->SystemHeapAlloc(size ? size : 1) : 0;
    if (!address) {
        REXLOG_WARN("XamAlloc: no room for {:#x} bytes (flags {:#010x})", size, flags);
        REX_STORE_U32(out, 0);
        ctx.r3.u64 = kOutOfMemory;
        return;
    }
    if (!(flags & kXamAllocNoZero)) std::memset(base + address, 0, size);
    {
        std::lock_guard lock(g_mutex);
        g_ours.insert(address);
    }
    REX_STORE_U32(out, address);
    ctx.r3.u64 = 0;
}

// XamFree(address)
extern "C" REX_FUNC(__imp__XamFree) {
    const uint32_t address = ctx.r3.u32;
    bool ours = false;
    {
        std::lock_guard lock(g_mutex);
        ours = g_ours.erase(address) != 0;
    }
    if (ours) {
        if (rex::kernel::ISystemHeap* heap = band3::sdk::SystemHeap()) heap->SystemHeapFree(address);
        ctx.r3.u64 = 0;
        return;
    }
    static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XamFree");
    if (sdk) sdk(ctx, base);
}
