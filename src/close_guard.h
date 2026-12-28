#pragma once
#include <functional>

#include "Launcher/launcher_start.h"

// The window's close on rexglue v0.11, which gives an app no say in it (its
// UI system turns the close into rex::app::RequestShutdown, after telling the
// listeners, who can't refuse): band3 drops the close in SDL's event filter
// when launcher::AnswerClose says it isn't to close, as v0.10's
// OnWindowCloseRequested refused it. band3's own Quit (RequestShutdown) never
// comes here.

namespace band3::close_guard {

// From now on, every close of the window (SDL_EVENT_WINDOW_CLOSE_REQUESTED,
// and the SDL_EVENT_QUIT SDL sends after it for the last window or for the
// system) asks `answer`, on the thread that pumps SDL's events (the UI
// thread), inside SDL's event code: it only reads state. kRefuse and kAsk drop
// the close; kAsk then calls `ask` once (a close and the quit after it ask
// once), which should post its work rather than do it there.
//
// Alt+Enter goes the same way (launcher/fullscreen_key.h): the filter takes the
// Enter, so it isn't the game's, a bind's or ImGui's, which v0.11's UI system
// feeds keys its listeners mark handled too, and calls `fullscreen`, which
// should post its work.
void Start(std::function<launcher::CloseAnswer()> answer, std::function<void()> ask,
           std::function<void()> fullscreen);

// closes and keys go through untouched again
void Stop();

}  // namespace band3::close_guard
