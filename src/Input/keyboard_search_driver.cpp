#include "keyboard_search_driver.h"
#include <imgui.h>
#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/module.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_video.h>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include "src/Input/input_system.h"

namespace band3::input {

namespace {

using keyboard_search::Key;
using keyboard_search::Mode;

// the most keys waiting for the game, which takes one a frame as RB3Enhanced
// does; a paste-sized burst fits
constexpr size_t kMaxQueued = 64;

// the game thread sets the mode and takes the keys, the window's events arrive
// on the UI thread
struct Shared {
    std::atomic<Mode> mode{Mode::kOff};
    std::mutex mutex;
    std::deque<Key> keys;
    // the UI system, while the listener runs: for the game thread to reach it
    std::atomic<rex::ui::IUISystem*> ui{nullptr};
};

Shared& State() {
    static Shared shared;
    return shared;
}

void Queue(const Key& key) {
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.keys.size() < kMaxQueued) shared.keys.push_back(key);
}

// the harness's keys arrive a frame or so after it hands them over (SDL's
// queue), so "as focused" lasts a moment past its last key
std::atomic<std::chrono::steady_clock::time_point> g_type_as_focused_until{};

// band3's only SDL window
SDL_Window* GameWindow() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* window = windows && count > 0 ? windows[0] : nullptr;
    SDL_free(windows);
    return window;
}

bool Has(rex::KeyModifiers modifiers, rex::KeyModifiers flag) {
    return (static_cast<uint8_t>(modifiers) & static_cast<uint8_t>(flag)) != 0;
}

// rexglue 0.11 port: the window's keys through the UI system's event listener
// (v0.10's window listeners are gone), added before band3's binds so the keys
// that type here are taken (handled) before a bind sees them.
//
// The window sends characters only while it's taking text (SDL's text input),
// and the SDK leaves that off: on, it brings up the input method's windows and
// on some systems an on-screen keyboard (Steam's, on the Deck). So it goes on
// at the first key that types where typing searches, whose own character comes
// from UsCharacter, and off when typing stops searching.
class KeyboardSearchListener final : public rex::ui::IUIEventListener {
public:
    explicit KeyboardSearchListener(rex::ui::IUISystem& ui) : ui_(ui) {}

    void OnUIEvent(const rex::ui::UIEvent&) override {}

    void OnInputEvent(rex::InputEvent& e) override {
        if (e.handled) return;
        if (e.type == rex::InputEvent::Type::kKeyDown) OnKeyDown(e);
        if (e.type == rex::InputEvent::Type::kKeyChar) OnKeyChar(e);
        // key ups are never taken, so a bind held as the mode changed comes up
    }

    // UI thread: typing doesn't search any more. Text input stays on if ImGui
    // is typing into one of its windows, which turns it off itself.
    void StopTyping() {
        if (!typing_) return;
        typing_ = false;
        if (ui_.GetImGuiIO().WantTextInput) return;
        if (SDL_Window* window = GameWindow()) SDL_StopTextInput(window);
    }

private:
    void OnKeyDown(rex::InputEvent& e) {
        const Mode mode = Current();
        const auto vk = static_cast<uint16_t>(e.key);
        const bool shift = Has(e.modifiers, rex::KeyModifiers::kShift);
        const bool ctrl = Has(e.modifiers, rex::KeyModifiers::kCtrl);
        const bool alt = Has(e.modifiers, rex::KeyModifiers::kAlt);
        const keyboard_search::DownAction action = keyboard_search::OnKeyDown(mode, vk, shift, ctrl, alt);
        if (action.send) Queue(*action.send);
        SDL_Window* window = GameWindow();
        if (action.types && window && !SDL_TextInputActive(window)) {
            SDL_StartTextInput(window);
            typing_ = true;
            // this key's character has gone by
            const std::optional<uint32_t> ch = keyboard_search::UsCharacter(vk, shift);
            if (ch && !ctrl && !alt) {
                if (const auto key = keyboard_search::OnChar(mode, *ch, shift, false, false)) Queue(*key);
            }
        }
        if (action.consume) e.handled = true;
    }

    // a character the window took as text
    void OnKeyChar(rex::InputEvent& e) {
        rex::hid::IInputSystem* input = REX_INTERFACE(rex::hid::IInputSystem);
        const rex::KeyModifiers modifiers = input ? input->GetModifiers() : rex::KeyModifiers::kNone;
        const std::optional<Key> key =
            keyboard_search::OnChar(Current(), e.character, Has(modifiers, rex::KeyModifiers::kShift),
                                    Has(modifiers, rex::KeyModifiers::kCtrl),
                                    Has(modifiers, rex::KeyModifiers::kAlt));
        if (!key) return;
        Queue(*key);
        e.handled = true;
    }

    // UI thread. The game's mode, while the keys are the game's: no band3
    // dialog holding the controller, the window in focus, and ImGui not taking
    // the keyboard for one of its windows.
    Mode Current() const {
        if (GameInputBlocked() || !(ui_.IsFocused() || std::chrono::steady_clock::now() < g_type_as_focused_until.load())) return Mode::kOff;
        if (ui_.GetImGuiIO().WantCaptureKeyboard) return Mode::kOff;
        return State().mode.load(std::memory_order_relaxed);
    }

    rex::ui::IUISystem& ui_;
    // text input was turned on here, for typing to search
    bool typing_ = false;
};

std::unique_ptr<KeyboardSearchListener> g_listener;
rex::ScopeGuard g_listening;

}

void StartKeyboardSearch(rex::ui::IUISystem& ui) {
    g_listener = std::make_unique<KeyboardSearchListener>(ui);
    g_listening = ui.AddEventListener(*g_listener);
    State().ui.store(&ui);
}

void StopKeyboardSearch() {
    State().ui.store(nullptr);
    if (g_listener) g_listener->StopTyping();
    g_listening.Reset();
    g_listener.reset();
}

void SetKeyboardSearchMode(Mode mode) {
    Shared& shared = State();
    if (shared.mode.exchange(mode, std::memory_order_relaxed) == mode || mode != Mode::kOff) return;
    // keys typed for a screen that's gone stay out of the next one
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.keys.clear();
    }
    if (auto* ui = shared.ui.load()) {
        ui->PostTask([] {
            if (g_listener) g_listener->StopTyping();
        });
    }
}

void TypeAsFocused(bool on) {
    if (on) g_type_as_focused_until.store(std::chrono::steady_clock::now() + std::chrono::seconds(2));
}

std::optional<Key> TakeKeyboardSearchKey() {
    Shared& shared = State();
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.keys.empty()) return std::nullopt;
    const Key key = shared.keys.front();
    shared.keys.pop_front();
    return key;
}

}
