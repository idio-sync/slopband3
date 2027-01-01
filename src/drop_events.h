#pragma once

// Files dropped on band3's window, from SDL, whose drop events the SDK's UI
// system doesn't hand to an app: an event watch, which sees every event as it
// comes and leaves close_guard's filter alone. Each drop goes whole to
// drop_runner.h. While files are held over the window a banner says what
// dropping them does.
//
// Windows doesn't let a program drop files on one running as administrator,
// so a band3 started that way never hears of them.

namespace band3::drop_events {

// UI thread, once the window's there
void Start();
void Stop();

}  // namespace band3::drop_events
