#include "drop_events.h"

#include <chrono>
#include <optional>
#include <string>
#include <utility>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <rex/logging/logger.h>

#include "Content/drop_batch.h"
#include "Content/drop_runner.h"
#include "notices.h"
#include "src/sdk_compat/filesystem.h"

namespace band3::drop_events {

namespace {

using Clock = std::chrono::steady_clock;
constexpr const char* kHoverKey = "drop hover";
// a banner lasts 4 s, and starts again when it's posted again
constexpr auto kHoverAgain = std::chrono::seconds(2);

// the thread that pumps SDL's events has these to itself
content::drop::DropBatch g_batch;
std::optional<Clock::time_point> g_hover;
bool g_watching = false;

void Hover() {
    const auto now = Clock::now();
    if (g_hover && now - *g_hover < kHoverAgain) return;
    g_hover = now;
    notices::Post({.key = kHoverKey, .title = "Add songs", .line = "Drop to add songs"});
}

void EndHover() {
    if (!g_hover) return;
    g_hover.reset();
    notices::Post({.key = kHoverKey, .end = true});
}

// Only takes what's dropped: the strings are SDL's, and go with the event
bool SDLCALL Watch(void*, SDL_Event* event) {
    std::optional<std::vector<std::filesystem::path>> drop;
    switch (event->type) {
        case SDL_EVENT_DROP_BEGIN:
            g_batch.Begin();
            break;
        case SDL_EVENT_DROP_POSITION:
            if (g_batch.open()) Hover();
            return true;
        case SDL_EVENT_DROP_FILE:
            if (event->drop.data) drop = g_batch.File(rex::string::to_path(event->drop.data));
            break;
        case SDL_EVENT_DROP_COMPLETE:
            EndHover();
            drop = g_batch.Complete();
            break;
        default:
            return true;
    }
    if (drop) content::drop::Drop(std::move(*drop));
    return true;
}

}  // namespace

void Start() {
    if (g_watching) return;
    if (!SDL_AddEventWatch(Watch, nullptr)) {
        REXLOG_WARN("Dropped songs: SDL gives no events, so none can be dropped: {}", SDL_GetError());
        return;
    }
    g_watching = true;
}

void Stop() {
    if (g_watching) SDL_RemoveEventWatch(Watch, nullptr);
    g_watching = false;
}

}  // namespace band3::drop_events
