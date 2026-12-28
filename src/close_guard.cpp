#include "close_guard.h"

#include <chrono>
#include <mutex>
#include <optional>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <rex/logging/logger.h>

#include "Launcher/binds.h"
#include "Launcher/fullscreen_key.h"
#include "Launcher/key_capture.h"

namespace band3::close_guard {

namespace {

using Clock = std::chrono::steady_clock;
// a close and the quit SDL sends right after it are one close
constexpr auto kOneClose = std::chrono::milliseconds(500);

std::mutex g_mutex;
std::function<launcher::CloseAnswer()> g_answer;
std::function<void()> g_ask;
std::function<void()> g_fullscreen;
launcher::FullscreenKey g_fullscreen_key;
std::optional<Clock::time_point> g_last_refused;

// false to drop the event: Alt+Enter's Enter, until it comes up
bool FilterKey(const SDL_Event& event) {
    std::function<void()> toggle;
    {
        std::lock_guard lock(g_mutex);
        if (!g_fullscreen) return true;
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            g_fullscreen_key.Clear();
            return true;
        }
        const SDL_KeyboardEvent& key = event.key;
        if (key.key != SDLK_RETURN && key.key != SDLK_KP_ENTER) return true;
        constexpr uint16_t kVkReturn = 0x0D;
        if (event.type == SDL_EVENT_KEY_UP) {
            g_fullscreen_key.Up(kVkReturn);
            return true;
        }
        const auto press = g_fullscreen_key.Down(
            kVkReturn, key.repeat, (key.mod & SDL_KMOD_SHIFT) != 0, (key.mod & SDL_KMOD_CTRL) != 0,
            (key.mod & SDL_KMOD_ALT) != 0, (key.mod & SDL_KMOD_GUI) != 0,
            launcher::KeyCaptureActive(binds::Frame()));
        if (!press.toggle) return !press.consume;
        toggle = g_fullscreen;
    }
    toggle();
    return false;
}

bool SDLCALL Filter(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP ||
        event->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        return FilterKey(*event);
    }
    if (event->type != SDL_EVENT_WINDOW_CLOSE_REQUESTED && event->type != SDL_EVENT_QUIT) return true;
    std::function<void()> ask;
    {
        std::lock_guard lock(g_mutex);
        if (!g_answer) return true;
        const launcher::CloseAnswer answer = g_answer();
        if (answer == launcher::CloseAnswer::kClose) return true;
        const auto now = Clock::now();
        const bool same_close = g_last_refused && now - *g_last_refused < kOneClose;
        g_last_refused = now;
        if (same_close) return false;
        if (answer == launcher::CloseAnswer::kRefuse) {
            REXLOG_INFO("Window: not closing while an update installs; band3 restarts once it's in place");
            return false;
        }
        ask = g_ask;
    }
    if (ask) ask();
    return false;
}

}  // namespace

void Start(std::function<launcher::CloseAnswer()> answer, std::function<void()> ask,
           std::function<void()> fullscreen) {
    {
        std::lock_guard lock(g_mutex);
        g_answer = std::move(answer);
        g_ask = std::move(ask);
        g_fullscreen = std::move(fullscreen);
        g_fullscreen_key.Clear();
        g_last_refused.reset();
    }
    SDL_SetEventFilter(&Filter, nullptr);
}

void Stop() {
    SDL_SetEventFilter(nullptr, nullptr);
    std::lock_guard lock(g_mutex);
    g_answer = nullptr;
    g_ask = nullptr;
    g_fullscreen = nullptr;
}

}  // namespace band3::close_guard
