#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Game/screen_list.h"

// A push that arrives while a pop is still pending. UIManager::PopScreen only
// marks the pop (kTransitionPop) and UIManager::Poll finishes it later, so a
// script that pops a screen and pushes another in the same frame (Rock Band 3
// Deluxe's first-run welcome: pop dx_welcome_screen, push
// hint_rb3_welcome_screen) reaches PushScreen with the pop pending.
// PushScreen's CancelTransition drops the pop, and it then pushes the screen
// that was being popped: the stack keeps it, and the screen under it stays
// pushed for good. With anything pushed, BandScreen::LoadPanels skips
// LoadInterstitials, so the transition vignettes keep the main menu's table,
// and the taxi vignette into Customize Character sends the game back into
// itself forever.
//
// Here the push replaces the screen being popped instead: GotoScreenImpl to
// the new screen, which cancels the pop just as PushScreen's own
// CancelTransition does, without pushing the popped screen. The stack is then
// what pop-then-push means, the new screen over the one the pop returned to.
// Pushes with no pop pending are untouched. (rb3-xenon ui/UI.cpp for the
// retail functions.)

extern "C" void __imp__UIManager__PushScreen(PPCContext& ctx, uint8_t* base);
REX_EXTERN(UIManager__GotoScreenImpl);

namespace {

constexpr uint32_t kUIManager_TransitionState = 0x10;
// the pushed screens, a std::vector<UIScreen*>: its first, and the end of its last
constexpr uint32_t kUIManager_PushedBegin = 0x18;
constexpr uint32_t kUIManager_PushedEnd = 0x1c;
constexpr uint32_t kUIManager_CurrentScreen = 0x2c;
constexpr uint32_t kUIManager_TransitionScreen = 0x30;
constexpr uint32_t kUIScreen_Name = 0x18;
constexpr uint32_t kTransitionPop = 3;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

const char* ScreenName(uint8_t* base, uint32_t screen) {
    const uint32_t name = screen ? Load32(base, screen + kUIScreen_Name) : 0;
    return name ? rex::memory::GuestPtr<const char*>(base, name) : "(none)";
}

}

// UIManager::PushScreen(UIManager*, UIScreen*)
extern "C" REX_FUNC(UIManager__PushScreen)
{
    const uint32_t ui = ctx.r3.u32;
    const uint32_t screen = ctx.r4.u32;
    if (!ui || !screen || Load32(base, ui + kUIManager_TransitionState) != kTransitionPop) {
        __imp__UIManager__PushScreen(ctx, base);
        return;
    }
    const uint32_t popping = Load32(base, ui + kUIManager_CurrentScreen);
    REXLOG_INFO("UI: {} is pushed while {} is being popped; it replaces that screen",
                ScreenName(base, screen), ScreenName(base, popping));

    // UIManager::GotoScreenImpl(UIManager*, UIScreen*, bool force, bool back)
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    call.r3.u64 = ui;
    call.r4.u64 = screen;
    call.r5.u64 = 0;
    call.r6.u64 = 0;
    UIManager__GotoScreenImpl(call, base);
}

// A screen pushed while the pushed screens are polled. UIManager::Poll goes over
// them with a pointer into their vector until it equals the vector's end. When
// one's Poll pushes another screen, the vector takes new memory for it, so the
// pointer is left in the old, never meets the end, and the game crashes calling
// whatever comes after. A Rock Band 3 Deluxe main menu under a warning screen
// does that when the songs finish loading and there's an award to show.
//
// The position is kept over each Poll here, and the pointer made again from it.

namespace {

// the screen UIManager::Poll is polling, and the vector then
struct PolledScreen {
    uint32_t begin, end, index;
};
thread_local PolledScreen t_polled;

uint8_t* GuestBase() { return band3::sdk::Membase(); }

}

void UIPollScreenHook(PPCRegister& r29, PPCRegister& r30) {
    uint8_t* base = GuestBase();
    const uint32_t begin = Load32(base, r30.u32 + kUIManager_PushedBegin);
    t_polled = {begin, Load32(base, r30.u32 + kUIManager_PushedEnd), (r29.u32 - begin) / 4};
}

void UIPolledScreenHook(PPCRegister& r29, PPCRegister& r30) {
    uint8_t* base = GuestBase();
    const uint32_t begin = Load32(base, r30.u32 + kUIManager_PushedBegin);
    const uint32_t end = Load32(base, r30.u32 + kUIManager_PushedEnd);
    if (begin == t_polled.begin && end == t_polled.end) return;
    REXLOG_INFO("UI: the pushed screens went from {} to {} while they were polled; going to {}",
                (t_polled.end - t_polled.begin) / 4, (end - begin) / 4,
                ScreenName(base, Load32(base, r30.u32 + kUIManager_TransitionScreen)));
    r29.u64 = band3::ScreenListEntry(begin, end, t_polled.index);
}
