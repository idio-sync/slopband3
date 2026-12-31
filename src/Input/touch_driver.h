#pragma once
#include <cstdint>
#include "touch_play.h"

// The touch screen's fingers, from SDL, to what they play (touch_play.h) and to
// the mouse in menus (touch_pointer.h), while touch_controls is on. What they
// play goes in player 1's virtual instrument, which touch_controls plugs in, so
// the game sees an ordinary Xbox 360 guitar, drum kit or keytar.
//
// Fingers come through an SDL event watch, on whichever thread SDL gets them
// (Android's UI thread), rather than with the window's events once a frame: a
// note's time is when the finger landed.

namespace rex::ui {
class IUISystem;
}

namespace band3::input::touch {

// UI thread, once the window's there and the settings have loaded
void Start(rex::ui::IUISystem& ui);
void Stop();

// the launcher is up: its screens take the fingers, and nothing is drawn
void SetHidden(bool hidden);

// what the overlay draws, UI thread; `window_w` and `window_h` are the
// window's size now, which the lanes and buttons go by from here on
struct View {
    bool shown = false;
    bool playing = false;
    // touch_guides: the lanes' outlines while nothing is on them
    bool guides = true;
    InstrumentKind kind = InstrumentKind::kGuitar;
    Layout layout = Layout::kHighway;
    uint32_t lit_lanes = 0;
};
View UpdateView(float window_w, float window_h);

}
