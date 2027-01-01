// Checks the touch screen as an instrument (src/Input/touch_play.cpp): which
// lane a finger is on at each window shape, and what taps, chords, sustains and
// quick repeats come to on a guitar, drums and keys.

#include <doctest/doctest.h>
#include <chrono>
#include <cstdint>
#include "src/Input/touch_play.h"

using namespace band3::input;
using namespace band3::input::touch;
using namespace std::chrono_literals;

namespace {

const Clock::time_point t0 = Clock::time_point{} + 1h;
constexpr auto kGuitar = InstrumentKind::kGuitar;
constexpr auto kDrums = InstrumentKind::kDrums;
constexpr auto kKeys = InstrumentKind::kKeys;
constexpr float kW = 1280, kH = 720;

// the middle of a lane's target
Point Lane(InstrumentKind kind, int lane, float w = kW, float h = kH, Layout layout = Layout::kHighway) {
    const auto q = LaneTarget(kind, layout, lane, w, h);
    return {(q[0].x + q[1].x + q[2].x + q[3].x) / 4, (q[0].y + q[2].y) / 2};
}

TouchPlay Playing(InstrumentKind kind) {
    TouchPlay play;
    play.Set(kind, Layout::kHighway, kW, kH);
    play.SetPlaying(true);
    return play;
}

InstrumentInputs At(TouchPlay& play, Clock::time_point now) {
    InstrumentInputs in;
    play.Apply(in, now);
    return in;
}

uint32_t Frets(const InstrumentInputs& in) {
    uint32_t bits = 0;
    for (int f = 0; f < kFretCount; f++) bits |= in.guitar.frets[size_t(f)] ? 1u << f : 0;
    return bits;
}

bool Strums(const InstrumentInputs& in) { return in.guitar.strum_up || in.guitar.strum_down; }

int KeysDown(const InstrumentInputs& in) {
    int down = 0;
    for (const uint8_t v : in.keys.keys) down += v != 0;
    return down;
}

}

TEST_CASE("touch: the lanes are where the game draws them") {
    // the targets' middles in docs/images/music-video.jpg, 1280x720
    const float seen[] = {475, 558, 640, 722, 805};
    for (int l = 0; l < 5; l++) {
        CHECK(LaneAt(kGuitar, Layout::kHighway, {seen[l], 597}, 1280, 720) == l);
        CHECK(Lane(kGuitar, l).x == doctest::Approx(seen[l]).epsilon(0.01));
    }
    // and in ultrawide.jpg, 2560x1080
    const float wide[] = {1034, 1160, 1280, 1402, 1532};
    for (int l = 0; l < 5; l++) {
        CHECK(LaneAt(kGuitar, Layout::kHighway, {wide[l], 893}, 2560, 1080) == l);
        CHECK(Lane(kGuitar, l, 2560, 1080).x == doctest::Approx(wide[l]).epsilon(0.01));
    }
}

TEST_CASE("touch: a lane follows the highway's perspective") {
    // a note half way up in music-video.jpg: red at 582, 447
    CHECK(LaneAt(kGuitar, Layout::kHighway, {582, 447}, 1280, 720) == 1);
    // too far up the highway to be aimed at
    CHECK(LaneAt(kGuitar, Layout::kHighway, {595, 372}, 1280, 720) == -1);
}

TEST_CASE("touch: every lane's target plays that lane, whatever the window and layout") {
    const float windows[][2] = {{1280, 720}, {2400, 1080}, {3120, 1440}, {2048, 1536}, {1920, 1200}};
    for (const auto& w : windows) {
        for (const Layout layout : {Layout::kHighway, Layout::kWide}) {
            for (const InstrumentKind kind : {kGuitar, kDrums, kKeys}) {
                for (int l = 0; l < (kind == kDrums ? 5 : LaneCount(kind)); l++) {
                    CAPTURE(w[0]);
                    CAPTURE(l);
                    const Point p = Lane(kind, l, w[0], w[1], layout);
                    CHECK(LaneAt(kind, layout, p, w[0], w[1]) == l);
                    // and no button is over it
                    CHECK_FALSE(ButtonAt(kind, true, p, w[0], w[1]));
                }
            }
        }
    }
}

TEST_CASE("touch: the outer lanes reach past the highway, and the kick is beyond the pads") {
    CHECK(LaneAt(kGuitar, Layout::kHighway, {380, 597}, kW, kH) == 0);
    CHECK(LaneAt(kGuitar, Layout::kHighway, {900, 597}, kW, kH) == 4);
    CHECK(LaneAt(kGuitar, Layout::kHighway, {100, 597}, kW, kH) == -1);
    CHECK(LaneAt(kDrums, Layout::kHighway, {100, 597}, kW, kH) == kKickLane);
    CHECK(LaneAt(kDrums, Layout::kHighway, {640, 690}, kW, kH) == kKickLane);
    CHECK(LaneAt(kDrums, Layout::kHighway, {100, 200}, kW, kH) == -1);
}

TEST_CASE("touch: the buttons are on the window and apart") {
    for (const bool playing : {false, true}) {
        const auto buttons = Buttons(kGuitar, playing, 2400, 1080);
        for (size_t a = 0; a < buttons.size(); a++) {
            CHECK(buttons[a].box.x0 >= 0);
            CHECK(buttons[a].box.y0 >= 0);
            CHECK(buttons[a].box.x1 <= 2400);
            CHECK(buttons[a].box.y1 <= 1080);
            CHECK(ButtonAt(kGuitar, playing, buttons[a].box.Centre(), 2400, 1080) == buttons[a].button);
        }
    }
}

TEST_CASE("touch guitar: a tap frets and strums at once, and the fret outlasts it") {
    TouchPlay play = Playing(kGuitar);
    CHECK(play.Down(1, Lane(kGuitar, 2), t0).lane == 2);
    play.Up(1, t0 + 5ms);
    InstrumentInputs in = At(play, t0 + 6ms);
    CHECK(Frets(in) == 0b00100);
    CHECK(Strums(in));
    in = At(play, t0 + 50ms);
    CHECK(Frets(in) == 0b00100);
    CHECK_FALSE(Strums(in));
    CHECK(Frets(At(play, t0 + 100ms)) == 0);
}

TEST_CASE("touch guitar: a chord's fingers share a strum") {
    TouchPlay play = Playing(kGuitar);
    play.Down(1, Lane(kGuitar, 0), t0);
    const bool up = At(play, t0).guitar.strum_up;
    play.Down(2, Lane(kGuitar, 1), t0 + 15ms);
    const InstrumentInputs in = At(play, t0 + 16ms);
    CHECK(Frets(in) == 0b00011);
    CHECK(in.guitar.strum_up == up);
    CHECK_FALSE((in.guitar.strum_up && in.guitar.strum_down));
    // held, it sustains without another strum
    CHECK(Frets(At(play, t0 + 2s)) == 0b00011);
    CHECK_FALSE(Strums(At(play, t0 + 2s)));
}

TEST_CASE("touch guitar: a finger still down from the last note doesn't fret the next") {
    TouchPlay play = Playing(kGuitar);
    play.Down(1, Lane(kGuitar, 3), t0);
    const bool up = At(play, t0).guitar.strum_up;
    play.Down(2, Lane(kGuitar, 1), t0 + 80ms);
    const InstrumentInputs in = At(play, t0 + 80ms);
    CHECK(Frets(in) == 0b00010);
    // a strum of its own: the other way
    CHECK(in.guitar.strum_up == !up);
    CHECK(in.guitar.strum_down == up);
}

TEST_CASE("touch guitar: dragging a held note works the whammy bar") {
    TouchPlay play = Playing(kGuitar);
    const Point p = Lane(kGuitar, 2);
    play.Down(1, p, t0);
    CHECK(At(play, t0).guitar.whammy == 0);
    play.Move(1, {p.x, p.y - 10});
    CHECK(At(play, t0).guitar.whammy == 0);
    play.Move(1, {p.x, p.y - 60});
    CHECK(At(play, t0).guitar.whammy > 0.3f);
    play.Move(1, {p.x, p.y + 400});
    CHECK(At(play, t0).guitar.whammy == 1);
}

TEST_CASE("touch drums: hits are pulses, a quick second one after a gap") {
    TouchPlay play = Playing(kDrums);
    play.Down(1, Lane(kDrums, kRedPad), t0);
    play.Down(2, {640, 690}, t0);
    InstrumentInputs in = At(play, t0);
    CHECK(in.drums.pads[kRedPad] > 0);
    CHECK(in.drums.pads[kYellowPad] == 0);
    CHECK(in.drums.kick1);
    play.Down(3, Lane(kDrums, kRedPad), t0 + 10ms);
    // held down, the first still ends
    int presses = 1;
    bool on = true;
    for (auto t = t0 + 1ms; t < t0 + 300ms; t += 4ms) {
        const bool now_on = At(play, t).drums.pads[kRedPad] > 0;
        if (now_on && !on) presses++;
        on = now_on;
    }
    CHECK(presses == 2);
    CHECK_FALSE(on);
}

TEST_CASE("touch keys: the lanes are the notes the game takes for them") {
    // C, D, E, F and G, as JoypadMidiController reads them
    constexpr int kNotes[] = {0, 2, 4, 5, 7};
    for (int lane = 0; lane < 5; lane++) {
        TouchPlay play = Playing(kKeys);
        play.Down(1, Lane(kKeys, lane), t0);
        const InstrumentInputs in = At(play, t0 + 1ms);
        CHECK(KeysDown(in) == 1);
        CHECK(in.keys.keys[size_t(kNotes[lane])] != 0);
    }
}

TEST_CASE("touch keys: keys hold, and a second finger on one presses it again") {
    TouchPlay play = Playing(kKeys);
    play.Down(1, Lane(kKeys, 0), t0);
    play.Down(2, Lane(kKeys, 4), t0 + 200ms);
    CHECK(KeysDown(At(play, t0 + 1s)) == 2);
    play.Up(2, t0 + 1s);
    CHECK(KeysDown(At(play, t0 + 1s)) == 1);
    play.Down(3, Lane(kKeys, 0), t0 + 2s);
    CHECK(KeysDown(At(play, t0 + 2s + 4ms)) == 0);
    CHECK(KeysDown(At(play, t0 + 2s + 20ms)) == 1);
}

TEST_CASE("touch: the menus have buttons and no lanes, and a song starts with no fingers") {
    TouchPlay play;
    play.Set(kGuitar, Layout::kHighway, kW, kH);
    const auto landed = play.Down(1, Lane(kGuitar, 2), t0);
    CHECK(landed.lane == -1);
    CHECK_FALSE(landed.button);
    play.Press(Button::kBack, t0);
    CHECK(At(play, t0).guitar.nav.b);
    CHECK_FALSE(At(play, t0 + 200ms).guitar.nav.b);
    play.Press(Button::kUp, t0);
    CHECK(At(play, t0).guitar.nav.dpad_up);
    play.SetPlaying(true);
    const InstrumentInputs in = At(play, t0);
    CHECK_FALSE(in.guitar.nav.dpad_up);
    CHECK(Frets(in) == 0);
}

TEST_CASE("touch: pause and overdrive in a song") {
    TouchPlay play = Playing(kGuitar);
    for (const PlacedButton& b : Buttons(kGuitar, true, kW, kH)) {
        CHECK(play.Down(1, b.box.Centre(), t0).button == b.button);
        const InstrumentInputs in = At(play, t0);
        CHECK(in.guitar.nav.start == (b.button == Button::kPause));
        CHECK(in.guitar.nav.back == (b.button == Button::kOverdrive));
        CHECK_FALSE(Strums(in));
        play.Clear();
    }
}
