#include "window_mode.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <rex/logging/logger.h>

namespace band3::window_mode {

namespace {

// band3 has the one window, the SDK's
SDL_Window* Window() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* window = windows && count > 0 ? windows[0] : nullptr;
    SDL_free(windows);
    return window;
}

}  // namespace

bool IsFullscreen() {
    SDL_Window* window = Window();
    return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SetFullscreen(bool fullscreen) {
    SDL_Window* window = Window();
    if (window && !SDL_SetWindowFullscreen(window, fullscreen)) {
        REXLOG_WARN("Window: couldn't switch fullscreen {} ({})", fullscreen ? "on" : "off", SDL_GetError());
    }
}

bool PointerShown() { return SDL_CursorVisible(); }

void ShowPointer(bool show) {
    if (show) {
        SDL_ShowCursor();
    } else {
        SDL_HideCursor();
    }
}

}  // namespace band3::window_mode
