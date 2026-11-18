#include "mouse_menus_driver.h"
#include <imgui.h>
#include "src/sdk_compat/cvar.h"
#include <rex/input/input.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <SDL3/SDL_video.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include "src/Input/input_system.h"
#include "src/Input/mouse_menus.h"
#include "src/Input/song_state.h"
#include "src/settings.h"

namespace band3::input {

namespace {

// the game's players
constexpr uint32_t kMaxGuestUsers = 4;

// the window's events arrive on the UI thread, the game reads on its joypad
// thread
struct Shared {
    std::mutex mutex;
    MouseMenus mouse;
    // which players had a controller at their last read
    std::array<bool, kMaxGuestUsers> connected{};
    // the presses last added, and how far the packet numbers have been moved
    uint16_t added = 0;
    uint32_t packets = 0;

    // where the pointer last moved on the game, counted by `moves`, for the
    // hover (TakeHoverPointer)
    HoverPointer pointer;
    // a wheel notch left the pointer still where it was, until it moves on
    // (MovedOnFromWheel)
    bool parked = false;
    // the last move the game thread has acted on (HoverApplied), and the move
    // a click came with: the click's presses wait for the game to act on it,
    // so it lands on the row under the pointer, not the one highlighted before
    std::atomic<uint64_t> applied{0};
    uint64_t click_move = 0;
    MouseMenus::Clock::time_point click_at{};
};

// longest a click waits for the game to act on its move: the game thread may
// be loading, or not drawing a list at all
constexpr auto kClickWait = std::chrono::milliseconds(100);

// UI thread: the test harness's `mouse` hands the window events while it
// doesn't have focus; they count as a focused window's while this is on
std::atomic<std::chrono::steady_clock::time_point> g_mouse_as_focused_until{};

bool MouseAsFocusedNow() { return std::chrono::steady_clock::now() < g_mouse_as_focused_until.load(); }

Shared& State() {
    static Shared shared;
    return shared;
}

std::optional<MouseMenus::Button> ButtonFor(rex::MouseButton button) {
    switch (button) {
    case rex::MouseButton::kLeft:
        return MouseMenus::Button::kLeft;
    case rex::MouseButton::kRight:
        return MouseMenus::Button::kRight;
    default:
        return std::nullopt;
    }
}

// no song being played, where A and B are frets, and no band3 dialog holding
// the controller: a song's pause menu, its loading screen and results take
// the mouse
bool GameTakesPresses() {
    return REXCVAR_GET(mouse_menus) && !SongBeingPlayed() && !GameInputBlocked();
}

// the window's size in pixels: band3's only SDL window
std::pair<uint32_t, uint32_t> WindowPixels() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    int w = 0, h = 0;
    if (windows && count > 0) SDL_GetWindowSizeInPixels(windows[0], &w, &h);
    SDL_free(windows);
    return {uint32_t(std::max(w, 0)), uint32_t(std::max(h, 0))};
}

// rexglue 0.11 port: the window's mouse events through the UI system's event
// listener (v0.10's window listeners are gone). UI thread.
class MouseMenusListener final : public rex::ui::IUIEventListener {
public:
    explicit MouseMenusListener(rex::ui::IUISystem& ui) : ui_(ui) {}

    // v0.11 tells focus changes here (UIEvent::kFocus), not as an input event:
    // a button let go in another window never comes up, so what's held goes
    void OnUIEvent(const rex::ui::UIEvent& e) override {
        if (e.GetType() != rex::ui::UIEvent::Type::kFocus) return;
        std::lock_guard<std::mutex> lock(State().mutex);
        State().mouse.Clear();
    }

    void OnInputEvent(rex::InputEvent& e) override {
        switch (e.type) {
        case rex::InputEvent::Type::kButtonDown: OnMouseDown(e); break;
        case rex::InputEvent::Type::kMotion: OnMouseMove(e); break;
        case rex::InputEvent::Type::kButtonUp: OnMouseUp(e); break;
        case rex::InputEvent::Type::kWheel: OnMouseWheel(e); break;
        // a button let go in another window never comes up here
        case rex::InputEvent::Type::kFocusLost: {
            std::lock_guard<std::mutex> lock(State().mutex);
            State().mouse.Clear();
            break;
        }
        default: break;
        }
    }

private:
    void OnMouseDown(const rex::InputEvent& e) {
        const auto button = ButtonFor(e.button);
        if (!button || !TakesClicks()) return;
        Shared& shared = State();
        std::lock_guard<std::mutex> lock(shared.mutex);
        // a click hovers first, as a move: with none before it (a touch), or
        // on a pointer the wheel left still, its highlight moved off it
        shared.parked = false;
        const uint64_t before = shared.pointer.moves;
        MoveLocked(e);
        if (shared.pointer.moves == before) shared.pointer.moves++;
        shared.click_move = shared.pointer.moves;
        if (*button == MouseMenus::Button::kLeft) shared.pointer.select_move = shared.pointer.moves;
        shared.click_at = MouseMenus::Clock::now();
        shared.mouse.Press(*button);
    }

    void OnMouseMove(const rex::InputEvent& e) {
        if (!TakesClicks()) return;
        std::lock_guard<std::mutex> lock(State().mutex);
        MoveLocked(e);
    }

    // always: a press taken must end, wherever the button comes up
    void OnMouseUp(const rex::InputEvent& e) {
        const auto button = ButtonFor(e.button);
        if (!button) return;
        std::lock_guard<std::mutex> lock(State().mutex);
        State().mouse.Release(*button);
    }

    void OnMouseWheel(const rex::InputEvent& e) {
        if (!TakesClicks()) return;
        Shared& shared = State();
        std::lock_guard<std::mutex> lock(shared.mutex);
        // detents, as v0.10's 120 a notch
        constexpr int32_t kPerDetent = 120;
        shared.mouse.Scroll(static_cast<int32_t>(std::lround(e.scroll_y * kPerDetent)), kPerDetent);
        shared.parked = true;
    }

    // The window has focus, and ImGui doesn't want the mouse: it wants it over
    // any window band3 or the SDK draws, and whenever a modal dialog is up.
    bool TakesClicks() const {
        if (!GameTakesPresses() || !(ui_.IsFocused() || MouseAsFocusedNow())) return false;
        return !ui_.GetImGuiIO().WantCaptureMouse;
    }

    // with State().mutex held
    void MoveLocked(const rex::InputEvent& e) {
        Shared& shared = State();
        HoverPointer& pointer = shared.pointer;
        const int32_t x = static_cast<int32_t>(e.x), y = static_cast<int32_t>(e.y);
        if (pointer.moves && pointer.x == x && pointer.y == y) return;
        if (shared.parked) {
            if (!MovedOnFromWheel(x - pointer.x, y - pointer.y, pointer.height)) return;
            shared.parked = false;
        }
        pointer.x = x;
        pointer.y = y;
        const auto [width, height] = WindowPixels();
        pointer.width = width;
        pointer.height = height;
        pointer.moves++;
    }

    rex::ui::IUISystem& ui_;
};

std::unique_ptr<MouseMenusListener> g_listener;
rex::ScopeGuard g_listening;

}

void StartMouseMenus(rex::ui::IUISystem& ui) {
    g_listener = std::make_unique<MouseMenusListener>(ui);
    g_listening = ui.AddEventListener(*g_listener);
}

void StopMouseMenus() {
    g_listening.Reset();
    g_listener.reset();
}

void AddMouseMenuPresses(uint32_t user, rex::input::X_INPUT_STATE* state) {
    if (user >= kMaxGuestUsers) return;
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.connected[user] = state != nullptr;
    if (!state) return;
    // the game reads its players in order each pass, so the lower ones' are
    // this pass's
    for (uint32_t lower = 0; lower < user; lower++) {
        if (shared.connected[lower]) return;
    }

    uint16_t presses = 0;
    const auto now = MouseMenus::Clock::now();
    if (GameTakesPresses()) {
        // a click waits for the game to hover where it is
        const bool waiting = shared.applied.load() < shared.click_move &&
                             now - shared.click_at < kClickWait;
        if (!waiting) presses = shared.mouse.Buttons(now);
    } else {
        // a press waiting as a song starts mustn't land once it ends
        shared.mouse.Clear();
    }
    if (presses != shared.added) {
        shared.added = presses;
        shared.packets++;
    }
    state->gamepad.buttons = static_cast<uint16_t>(state->gamepad.buttons | presses);
    state->packet_number = state->packet_number + shared.packets;
}

std::optional<HoverPointer> TakeHoverPointer(uint64_t seen) {
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.pointer.moves == seen) return std::nullopt;
    return shared.pointer;
}

HoverPointer LastHoverPointer() {
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    return shared.pointer;
}

void HoverApplied(uint64_t moves, bool took_click) {
    Shared& shared = State();
    // before the click's presses are let go to the game
    if (took_click) {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.mouse.Drop(MouseMenus::Button::kLeft);
    }
    shared.applied.store(moves);
}

uint32_t MouseMenuPlayer() {
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    for (uint32_t user = 0; user < kMaxGuestUsers; user++) {
        if (shared.connected[user]) return user;
    }
    return 0;
}

// rexglue 0.11 port: the harness's events are pushed onto SDL's queue and
// arrive a frame or so later, so "as focused" lasts a moment past its last
// event rather than ending as the harness returns
void MouseAsFocused(bool on) {
    if (on) g_mouse_as_focused_until.store(std::chrono::steady_clock::now() + std::chrono::seconds(2));
}

}
