#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <atomic>
#include <chrono>
#include <thread>
#include "src/Render/sync_gpu/sync_graphics_system.h"
#include "src/sdk_export.h"

// VdInitializeRingBuffer under the emulated GPU. Rock Band 3 Deluxe sets its
// ring up again while booting. The SDK's CommandProcessor::InitializeRingBuffer
// (as of nightly 20260925) resets the read index alone, so its worker saw the
// old write index and ran the new ring's memory up to it: stale and half
// written packets ("INDIRECT RINGBUFFER: Failed to execute packet"), then a
// guest fault on the GPU thread, and the game waited on it forever on the
// intro movie, the window black. The write index goes back to "none written"
// too, as band3's sync-only GPU does (sync_cp.h), so nothing runs until the
// game writes CP_RB_WPTR for the new ring.

namespace {

// Reaches the command processor's protected ring state via pointers to
// member from a derived class. Never instantiated.
struct RingAccess : rex::graphics::CommandProcessor {
    static std::atomic<uint32_t>& WriteIndex(rex::graphics::CommandProcessor& cp) {
        return cp.*&RingAccess::write_ptr_index_;
    }
    static uint32_t ReadIndex(const rex::graphics::CommandProcessor& cp) {
        return cp.*&RingAccess::read_ptr_index_;
    }
};

// CommandProcessor's "nothing written" write index (command_processor.cpp)
constexpr uint32_t kNoWriteIndex = 0xBAADF00D;
// for the worker to finish what the old ring had; it's idle in practice
constexpr auto kDrainWait = std::chrono::milliseconds(100);

rex::graphics::CommandProcessor* EmulatedCommandProcessor() {
    // band3's own GPU resets its ring itself
    if (band3::render::sync_gpu::Active()) return nullptr;
    rex::system::KernelState* kernel = rex::system::kernel_state();
    rex::Runtime* runtime = kernel ? kernel->emulator() : nullptr;
    // not dynamic_cast: the Linux SDK hides GraphicsSystem's typeinfo in the
    // plugin, so band3 can't link one
    auto* graphics =
        runtime ? static_cast<rex::graphics::GraphicsSystem*>(runtime->graphics_system()) : nullptr;
    return graphics ? graphics->command_processor() : nullptr;
}

}  // namespace

extern "C" REX_FUNC(__imp__VdInitializeRingBuffer)
{
    static band3::SdkFunction* const sdk = band3::SdkExport("__imp__VdInitializeRingBuffer");
    const uint32_t ptr = ctx.r3.u32, size_log2 = ctx.r4.u32;
    rex::graphics::CommandProcessor* cp = EmulatedCommandProcessor();
    if (cp) {
        // The worker sets the read index after running a stretch, so one
        // still running the old ring would put it back after the reset.
        // Wait for it to catch up first.
        const auto deadline = std::chrono::steady_clock::now() + kDrainWait;
        for (;;) {
            const uint32_t write = RingAccess::WriteIndex(*cp).load();
            if (write == kNoWriteIndex || RingAccess::ReadIndex(*cp) == write) break;
            if (std::chrono::steady_clock::now() >= deadline) {
                REXLOG_WARN("ring buffer: the GPU was still running the old ring after {} ms",
                            kDrainWait.count());
                break;
            }
            std::this_thread::yield();
        }
    }
    if (sdk) sdk(ctx, base);
    if (cp) {
        RingAccess::WriteIndex(*cp).store(kNoWriteIndex);
        REXLOG_INFO("ring buffer: set up at {:08X}, 2^{} qwords; the emulated GPU waits for its "
                    "first write",
                    ptr, size_log2);
    }
}
