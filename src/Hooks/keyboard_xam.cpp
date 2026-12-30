#include "keyboard_xam.h"
#include <rex/kernel/types/status.h>
#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/string/text.h>
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include "generated/band3_init.h"
#include "src/Content/profiles.h"
#include "src/sdk_compat/kernel.h"
#include "src/sdk_export.h"

namespace {

namespace kx = rex::kernel;

// XOVERLAPPED
constexpr uint32_t kOverlapped_Result = 0x00, kOverlapped_Length = 0x04, kOverlapped_Event = 0x0C,
                   kOverlapped_ExtendedError = 0x18;
// the flag for a starting text shown selected (VKBD_HIGHLIGHT_TEXT)
constexpr uint32_t kHighlightText = 0x20000000;
// a text the game hands over is read no further than this
constexpr uint32_t kMaxGuestText = 1024;

// where the answer goes, in guest memory
struct Pending {
    uint32_t buffer = 0;
    // its size in UTF-16 units, the terminator's included
    uint32_t units = 0;
    uint32_t overlapped = 0;
};

std::mutex g_mutex;
bool g_shown = false;
std::optional<Pending> g_pending;
std::optional<band3::keyboard_xam::Request> g_request;

// a guest UTF-16 string (big-endian), as UTF-8; "" for a null one
std::string GuestText(uint8_t* base, uint32_t address) {
    std::u16string text;
    for (uint32_t i = 0; address && i < kMaxGuestText; i++) {
        const auto unit = static_cast<char16_t>(REX_LOAD_U16(address + i * 2));
        if (!unit) break;
        text += unit;
    }
    return rex::string::ToUTF8(text);
}

// Writes the answer and completes the game's call. On the UI thread, where the
// dispatcher's own Complete can't be used: it wants a guest thread's state.
void Complete(const Pending& pending, const std::optional<std::string>& text) {
    uint8_t* const base = band3::sdk::Membase();
    rex::kernel::IOverlappedDispatcher* const dispatcher = band3::sdk::Overlapped();
    if (!base || !dispatcher) return;
    if (text) {
        std::u16string units = rex::string::ToUTF16(*text);
        size_t length = std::min<size_t>(units.size(), pending.units - 1);
        // not half of a pair
        if (length && units[length - 1] >= 0xD800 && units[length - 1] < 0xDC00) length--;
        for (uint32_t i = 0; i < pending.units; i++) {
            REX_STORE_U16(pending.buffer + i * 2, i < length ? static_cast<uint16_t>(units[i]) : 0);
        }
    }
    // the game takes any result but "pending" for the end, then asks for the
    // extended error (VirtualKeyboard::PlatformPoll): that's there first
    const uint32_t error = text ? kx::X_ERROR_SUCCESS : kx::X_ERROR_CANCELLED;
    dispatcher->Publish([base, overlapped = pending.overlapped, error] {
        REX_STORE_U32(overlapped + kOverlapped_ExtendedError, error);
        std::atomic_thread_fence(std::memory_order_release);
        REX_STORE_U32(overlapped + kOverlapped_Result, kx::X_ERROR_SUCCESS);
        band3::sdk::SetGuestEvent(REX_LOAD_U32(overlapped + kOverlapped_Event));
    });
}

void Notify(uint32_t open) {
    if (auto* runtime = band3::sdk::Runtime()) {
        runtime->GetNotificationBroadcaster().BroadcastNotification(band3::profiles::kXnSysUi, open);
    }
}

}  // namespace

namespace band3::keyboard_xam {

void SetShown(bool shown) {
    {
        std::lock_guard lock(g_mutex);
        g_shown = shown;
    }
    if (!shown) Finish(std::nullopt);
}

std::optional<Request> TakeRequest() {
    std::lock_guard lock(g_mutex);
    return std::exchange(g_request, std::nullopt);
}

void Finish(const std::optional<std::string>& text) {
    std::optional<Pending> pending;
    {
        std::lock_guard lock(g_mutex);
        pending = std::exchange(g_pending, std::nullopt);
        g_request.reset();
    }
    if (!pending) return;
    REXLOG_INFO("keyboard: text entry {}", text ? "done" : "cancelled");
    Complete(*pending, text);
    Notify(0);
}

}  // namespace band3::keyboard_xam

// XamShowKeyboardUI(user, flags, default text, title, description, buffer,
// its size in characters, overlapped): answered later, through the overlapped
extern "C" REX_FUNC(__imp__XamShowKeyboardUI) {
    const uint32_t buffer = ctx.r8.u32, units = ctx.r9.u32, overlapped = ctx.r10.u32;
    if (!buffer || !units) {
        ctx.r3.u64 = kx::X_ERROR_INVALID_PARAMETER;
        return;
    }
    std::unique_lock lock(g_mutex);
    // no overlapped is a call that waits for its answer, which RB3 never makes
    if (!g_shown || !overlapped) {
        lock.unlock();
        static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XamShowKeyboardUI");
        if (sdk) {
            (*sdk)(ctx, base);
        } else {
            ctx.r3.u64 = kx::X_ERROR_FUNCTION_FAILED;
        }
        return;
    }
    if (g_pending) {
        // one at a time, as the system's
        ctx.r3.u64 = kx::X_ERROR_ACCESS_DENIED;
        return;
    }
    REX_STORE_U32(overlapped + kOverlapped_Length, 0);
    REX_STORE_U32(overlapped + kOverlapped_ExtendedError, kx::X_ERROR_IO_PENDING);
    REX_STORE_U32(overlapped + kOverlapped_Result, kx::X_ERROR_IO_PENDING);
    g_pending = Pending{.buffer = buffer, .units = units, .overlapped = overlapped};
    g_request = band3::keyboard_xam::Request{.title = GuestText(base, ctx.r6.u32),
                                             .description = GuestText(base, ctx.r7.u32),
                                             .text = GuestText(base, ctx.r5.u32),
                                             .selected = (ctx.r4.u32 & kHighlightText) != 0,
                                             .max_length = units - 1};
    REXLOG_INFO("keyboard: the game asked player {} for \"{}\" (flags {:#x}, up to {} characters)",
                ctx.r3.u32 + 1, g_request->title, ctx.r4.u32, units - 1);
    lock.unlock();
    Notify(1);
    ctx.r3.u64 = kx::X_ERROR_IO_PENDING;
}
