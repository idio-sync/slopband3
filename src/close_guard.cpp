#include "close_guard.h"

#include <chrono>
#include <mutex>
#include <optional>

#include <SDL3/SDL_events.h>
#include <rex/logging/logger.h>

namespace band3::close_guard {

namespace {

using Clock = std::chrono::steady_clock;
// a close and the quit SDL sends right after it are one close
constexpr auto kOneClose = std::chrono::milliseconds(500);

std::mutex g_mutex;
std::function<launcher::CloseAnswer()> g_answer;
std::function<void()> g_ask;
std::optional<Clock::time_point> g_last_refused;

bool SDLCALL Filter(void*, SDL_Event* event) {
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

void Start(std::function<launcher::CloseAnswer()> answer, std::function<void()> ask) {
    {
        std::lock_guard lock(g_mutex);
        g_answer = std::move(answer);
        g_ask = std::move(ask);
        g_last_refused.reset();
    }
    SDL_SetEventFilter(&Filter, nullptr);
}

void Stop() {
    SDL_SetEventFilter(nullptr, nullptr);
    std::lock_guard lock(g_mutex);
    g_answer = nullptr;
    g_ask = nullptr;
}

}  // namespace band3::close_guard
