// Checks a gamepad's frets and strums in a song (src/Input/gamepad_guitar.h):
// the default buttons change nothing, others fret in their place, and
// gamepad_auto_strum strums each fret once, a chord's together.

#include <doctest/doctest.h>
#include <chrono>
#include <utility>
#include <vector>
#include "src/Input/gamepad_guitar.h"

using namespace band3::input;
using namespace std::chrono_literals;

namespace {

using Clock = GamepadGuitar::Clock;
constexpr Clock::time_point t0{};
constexpr uint16_t kStrums = xbox::kDpadUp | xbox::kDpadDown;
// green to orange
constexpr uint16_t kFrets[] = {xbox::kButtonA, xbox::kButtonB, xbox::kButtonY, xbox::kButtonX,
                               xbox::kLeftShoulder};

Gamepad360 Pad(uint16_t buttons, uint8_t lt = 0, uint8_t rt = 0) {
    Gamepad360 pad;
    pad.buttons = buttons;
    pad.left_trigger = lt;
    pad.right_trigger = rt;
    return pad;
}

// what the game gets of Pad in a song: the whammy bar released, not halfway
Gamepad360 Played(uint16_t buttons, uint8_t lt = 0, uint8_t rt = 0) {
    Gamepad360 pad = Pad(buttons, lt, rt);
    pad.thumb_rx = -32768;
    return pad;
}

// L1, L2, R1, R2 and Cross, as issue #9 asks for
GamepadGuitar::Settings Shoulders(bool auto_strum = false) {
    return {.frets = {PadButton::kLeftBumper, PadButton::kLeftTrigger, PadButton::kRightBumper,
                      PadButton::kRightTrigger, PadButton::kA},
            .auto_strum = auto_strum};
}

GamepadGuitar::Settings AutoStrum() { return {.auto_strum = true}; }

GamepadGuitar::Settings DelayedStrum() { return {.auto_strum = true, .strum_delay = 20ms}; }

// Plays the pad `at` gives for each ms, read every 4 ms as the game does, and
// says which reads a strum starts at, with the frets it's on.
struct Strum {
    int ms;
    uint16_t frets;
    bool operator==(const Strum&) const = default;
};
template <typename At>
std::vector<Strum> Strums(const GamepadGuitar::Settings& settings, int length, At at) {
    GamepadGuitar guitar;
    guitar.Read({}, settings, true, t0);
    std::vector<Strum> out;
    uint16_t last = 0;
    for (int ms = 0; ms < length; ms += 4) {
        const uint16_t buttons = guitar.Read(at(ms), settings, true, t0 + std::chrono::milliseconds(ms)).buttons;
        const uint16_t strum = buttons & kStrums;
        CHECK(strum != kStrums);
        if (strum & ~last) out.push_back({ms, static_cast<uint16_t>(buttons & ~kStrums)});
        last = strum;
    }
    return out;
}

}

TEST_CASE("the settings' names are buttons, anything else none") {
    CHECK(ParsePadButton("a") == PadButton::kA);
    CHECK(ParsePadButton("lt") == PadButton::kLeftTrigger);
    CHECK(ParsePadButton("dpad_right") == PadButton::kDpadRight);
    CHECK_FALSE(ParsePadButton(""));
    CHECK_FALSE(ParsePadButton("start"));
    CHECK_FALSE(ParsePadButton("A"));
}

TEST_CASE("the default settings only let the whammy bar go") {
    GamepadGuitar guitar;
    for (int buttons = 0; buttons < 0x10000; buttons += 0x11) {
        Gamepad360 pad = Pad(static_cast<uint16_t>(buttons), static_cast<uint8_t>(buttons), 255);
        pad.thumb_rx = -1234;
        pad.thumb_ly = 30000;
        pad.thumb_ry = static_cast<int16_t>(buttons - 0x8000);
        const Gamepad360 played = guitar.Read(pad, {}, true, t0);
        CHECK(played.thumb_rx == -32768);
        pad.thumb_rx = -32768;
        CHECK(played == pad);
    }
}

TEST_CASE("other buttons fret in a song, and do nothing else") {
    GamepadGuitar guitar;
    const auto settings = Shoulders();
    CHECK(guitar.Read(Pad(xbox::kLeftShoulder), settings, true, t0) == Played(kFrets[kGreen]));
    CHECK(guitar.Read(Pad(0, 255), settings, true, t0) == Played(kFrets[kRed]));
    CHECK(guitar.Read(Pad(xbox::kRightShoulder), settings, true, t0) == Played(kFrets[kYellow]));
    CHECK(guitar.Read(Pad(0, 0, 255), settings, true, t0) == Played(kFrets[kBlue]));
    CHECK(guitar.Read(Pad(xbox::kButtonA), settings, true, t0) == Played(kFrets[kOrange]));
    // the usual frets' buttons no longer fret; the rest are untouched
    CHECK(guitar.Read(Pad(xbox::kButtonB | xbox::kButtonX | xbox::kButtonY), settings, true, t0) == Played(0));
    const uint16_t rest = xbox::kStart | xbox::kBack | kStrums;
    CHECK(guitar.Read(Pad(rest), settings, true, t0) == Played(rest));
}

TEST_CASE("a fret on the d-pad doesn't strum") {
    GamepadGuitar guitar;
    GamepadGuitar::Settings settings;
    settings.frets[kGreen] = PadButton::kDpadUp;
    CHECK(guitar.Read(Pad(xbox::kDpadUp), settings, true, t0) == Played(kFrets[kGreen]));
}

TEST_CASE("outside a song the pad is as it is") {
    GamepadGuitar guitar;
    const Gamepad360 pad = Pad(xbox::kButtonA | xbox::kLeftShoulder, 255, 255);
    CHECK(guitar.Read(pad, Shoulders(true), false, t0) == pad);
}

TEST_CASE("what's held as a song pauses isn't pressed in the menu") {
    for (const bool two_lanes : {false, true}) {
        CAPTURE(two_lanes);
        GamepadGuitar guitar;
        const GamepadGuitar::Settings settings{.two_lanes = two_lanes};
        const auto menu = [&](uint16_t buttons) {
            return guitar.Read(Pad(buttons), settings, false, t0).buttons;
        };
        guitar.Read(Pad(xbox::kButtonA | xbox::kDpadDown), settings, true, t0);
        CHECK(menu(xbox::kButtonA | xbox::kDpadDown | xbox::kStart) == xbox::kStart);
        // another button is a press of its own, and so is one pressed again
        CHECK(menu(xbox::kButtonA | xbox::kButtonB) == xbox::kButtonB);
        CHECK(menu(0) == 0);
        CHECK(menu(xbox::kButtonA) == xbox::kButtonA);
        // and playing again, all of them are the guitar's
        CHECK(guitar.Read(Pad(xbox::kButtonA), settings, true, t0).buttons != 0);
    }
}

TEST_CASE("a trigger at its edge stays the fret it was") {
    GamepadGuitar guitar;
    const auto settings = Shoulders();
    CHECK(guitar.Read(Pad(0, 63), settings, true, t0).buttons == 0);
    CHECK(guitar.Read(Pad(0, 64), settings, true, t0).buttons == kFrets[kRed]);
    CHECK(guitar.Read(Pad(0, 41), settings, true, t0).buttons == kFrets[kRed]);
    CHECK(guitar.Read(Pad(0, 39), settings, true, t0).buttons == 0);
    CHECK(guitar.Read(Pad(0, 63), settings, true, t0).buttons == 0);
}

TEST_CASE("without auto strum, nothing strums") {
    CHECK(Strums({}, 400, [](int ms) { return Pad(ms < 200 ? kFrets[kGreen] : 0); }).empty());
}

TEST_CASE("a fret is strummed at once unless there's a delay") {
    CHECK(Strums(AutoStrum(), 1000, [](int) { return Pad(kFrets[kGreen]); }) ==
          std::vector<Strum>{{0, kFrets[kGreen]}});
    // a note each 60 ms, held for half of it
    const auto run = [](int ms) { return Pad(ms % 60 < 30 ? kFrets[ms / 60 % 5] : 0); };
    CHECK(Strums(AutoStrum(), 300, run) == std::vector<Strum>{{0, kFrets[0]}, {60, kFrets[1]},
                                                              {120, kFrets[2]}, {180, kFrets[3]},
                                                              {240, kFrets[4]}});
}

TEST_CASE("a fret is strummed once, after the delay, however long it's held") {
    CHECK(Strums(DelayedStrum(), 1000, [](int) { return Pad(kFrets[kGreen]); }) ==
          std::vector<Strum>{{20, kFrets[kGreen]}});
}

TEST_CASE("a chord's frets a few ms apart are one strum") {
    const auto at = [](int ms) {
        return Pad(static_cast<uint16_t>(kFrets[kGreen] | (ms >= 12 ? kFrets[kYellow] : 0)));
    };
    CHECK(Strums(DelayedStrum(), 400, at) ==
          std::vector<Strum>{{20, static_cast<uint16_t>(kFrets[kGreen] | kFrets[kYellow])}});
}

TEST_CASE("a tap shorter than the delay still frets its strum") {
    CHECK(Strums(DelayedStrum(), 400, [](int ms) { return Pad(ms < 8 ? kFrets[kRed] : 0); }) ==
          std::vector<Strum>{{20, kFrets[kRed]}});
}

TEST_CASE("a fast run strums each note, on its own fret, with a delay too") {
    // a note each 60 ms, held for half of it
    const auto at = [](int ms) { return Pad(ms % 60 < 30 ? kFrets[ms / 60 % 5] : 0); };
    CHECK(Strums(DelayedStrum(), 300, at) == std::vector<Strum>{{20, kFrets[0]}, {80, kFrets[1]},
                                                                {140, kFrets[2]}, {200, kFrets[3]},
                                                                {260, kFrets[4]}});
}

TEST_CASE("letting a fret go doesn't strum the one under it") {
    const auto at = [](int ms) {
        return Pad(static_cast<uint16_t>(kFrets[kGreen] | (ms >= 100 && ms < 200 ? kFrets[kRed] : 0)));
    };
    const auto strums = Strums(AutoStrum(), 400, at);
    REQUIRE(strums.size() == 2);
    CHECK(strums[1].ms == 100);
}

TEST_CASE("the new buttons strum too") {
    CHECK(Strums(Shoulders(true), 200, [](int) { return Pad(xbox::kLeftShoulder, 255); }) ==
          std::vector<Strum>{{0, static_cast<uint16_t>(kFrets[kGreen] | kFrets[kRed])}});
}

TEST_CASE("the frets held as a song resumes aren't strummed") {
    GamepadGuitar guitar;
    const Gamepad360 pad = Pad(kFrets[kGreen]);
    guitar.Read(pad, AutoStrum(), false, t0);
    for (int ms = 0; ms < 200; ms += 4) {
        CHECK(guitar.Read(pad, AutoStrum(), true, t0 + std::chrono::milliseconds(ms)) == Played(kFrets[kGreen]));
    }
}

TEST_CASE("the d-pad still strums with auto strum on") {
    GamepadGuitar guitar;
    CHECK(guitar.Read(Pad(xbox::kDpadDown), AutoStrum(), true, t0) == Played(xbox::kDpadDown));
}

TEST_CASE("the strum on other buttons: they do nothing else, and the d-pad stops strumming") {
    GamepadGuitar guitar;
    auto settings = Shoulders();
    settings.strum_up = PadButton::kY;
    settings.strum_down = PadButton::kB;
    CHECK(guitar.Read(Pad(xbox::kButtonY), settings, true, t0) == Played(xbox::kDpadUp));
    CHECK(guitar.Read(Pad(xbox::kButtonB | xbox::kLeftShoulder), settings, true, t0) ==
          Played(xbox::kDpadDown | kFrets[kGreen]));
    CHECK(guitar.Read(Pad(kStrums), settings, true, t0) == Played(0));
    // once out of the song and let go
    guitar.Read(Pad(0), settings, false, t0);
    CHECK(guitar.Read(Pad(kStrums), settings, false, t0) == Pad(kStrums));
}

TEST_CASE("the strum on a stick, which stays put at its edge and leaves the whammy") {
    GamepadGuitar guitar;
    GamepadGuitar::Settings settings;
    settings.strum_up = PadButton::kRightStickUp;
    settings.strum_down = PadButton::kRightStickDown;
    const auto read = [&](int16_t y) {
        Gamepad360 pad = Pad(0);
        pad.thumb_rx = 25000;
        pad.thumb_ry = y;
        const Gamepad360 out = guitar.Read(pad, settings, true, t0);
        CHECK(out.thumb_rx > 0);
        CHECK(out.thumb_ry == 0);
        return out.buttons;
    };
    CHECK(read(15000) == 0);
    CHECK(read(32767) == xbox::kDpadUp);
    CHECK(read(12000) == xbox::kDpadUp);
    CHECK(read(9000) == 0);
    CHECK(read(-32768) == xbox::kDpadDown);
}

TEST_CASE("a button with a fret and a strum on it only frets") {
    GamepadGuitar guitar;
    GamepadGuitar::Settings settings;
    settings.strum_down = PadButton::kA;
    CHECK(guitar.Read(Pad(xbox::kButtonA), settings, true, t0) == Played(kFrets[kGreen]));
}

TEST_CASE("the whammy bar's names, anything else none") {
    CHECK(ParsePadWhammy("rs_x") == PadWhammy::kRightStickX);
    CHECK(ParsePadWhammy("lt") == PadWhammy::kLeftTrigger);
    CHECK(ParsePadWhammy("none") == PadWhammy::kNone);
    CHECK_FALSE(ParsePadWhammy(""));
    CHECK_FALSE(ParsePadWhammy("rs_up"));
}

TEST_CASE("the whammy bar goes as far as its stick does, either way, or its trigger") {
    struct Case {
        PadWhammy whammy;
        int16_t Gamepad360::*axis;
    };
    for (const Case& c : {Case{PadWhammy::kLeftStickX, &Gamepad360::thumb_lx},
                          Case{PadWhammy::kLeftStickY, &Gamepad360::thumb_ly},
                          Case{PadWhammy::kRightStickX, &Gamepad360::thumb_rx},
                          Case{PadWhammy::kRightStickY, &Gamepad360::thumb_ry}}) {
        GamepadGuitar guitar;
        const GamepadGuitar::Settings settings{.whammy = c.whammy};
        guitar.Read({}, settings, true, t0);
        const auto bar = [&](int16_t value) {
            Gamepad360 pad;
            pad.*c.axis = value;
            Gamepad360 out = guitar.Read(pad, settings, true, t0);
            const int16_t whammy = std::exchange(out.thumb_rx, int16_t{0});
            // the stick does nothing else
            CHECK(out == Gamepad360{});
            return whammy;
        };
        CHECK(bar(0) == -32768);
        CHECK(bar(GamepadGuitar::kWhammyStickRest) == -32768);
        CHECK(bar(32767) == 32767);
        CHECK(bar(-32768) == 32767);
        CHECK(bar(20000) > bar(12000));
        CHECK(bar(-20000) == bar(20000));
    }
    GamepadGuitar guitar;
    const GamepadGuitar::Settings right{.whammy = PadWhammy::kRightTrigger};
    CHECK(guitar.Read(Pad(0, 0, 0), right, true, t0).thumb_rx == -32768);
    CHECK(guitar.Read(Pad(0, 0, 255), right, true, t0).thumb_rx == 32767);
    CHECK(guitar.Read(Pad(0, 0, 255), right, true, t0).right_trigger == 0);
    CHECK(guitar.Read(Pad(0, 200, 0), right, true, t0) == Played(0, 200, 0));
}

TEST_CASE("the whammy bar elsewhere, or none, leaves the right stick nothing") {
    GamepadGuitar guitar;
    Gamepad360 pad;
    for (const PadWhammy whammy : {PadWhammy::kLeftStickX, PadWhammy::kNone}) {
        pad.thumb_rx = 30000;
        CHECK(guitar.Read(pad, {.whammy = whammy}, true, t0).thumb_rx == -32768);
    }
}

TEST_CASE("a trigger or a stick's direction that frets or strums doesn't whammy") {
    GamepadGuitar guitar;
    auto settings = Shoulders();
    settings.whammy = PadWhammy::kRightTrigger;
    CHECK(guitar.Read(Pad(0, 0, 255), settings, true, t0) == Played(kFrets[kBlue]));
    settings.strum_down = PadButton::kRightStickDown;
    settings.whammy = PadWhammy::kRightStickY;
    Gamepad360 pad;
    pad.thumb_ry = -32768;
    CHECK(guitar.Read(pad, settings, true, t0) == Played(xbox::kDpadDown));
    pad.thumb_ry = 32767;
    CHECK(guitar.Read(pad, settings, true, t0).thumb_rx == 32767);
}

TEST_CASE("out of a song the whammy's stick is left alone") {
    GamepadGuitar guitar;
    Gamepad360 pad;
    pad.thumb_lx = 20000;
    pad.thumb_rx = 1000;
    CHECK(guitar.Read(pad, {.whammy = PadWhammy::kLeftStickX}, false, t0) == pad);
}

TEST_CASE("a guitar that doesn't say it's one keeps its own bar, which rests at the far left") {
    GamepadGuitar guitar;
    Gamepad360 pad;
    const auto read = [&](int16_t bar, bool playing) {
        pad.thumb_rx = bar;
        return guitar.Read(pad, {}, playing, t0).thumb_rx;
    };
    read(-32768, false);
    for (const int bar : {-32768, -5000, 0, 5000, 32767}) CHECK(read(int16_t(bar), true) == bar);
    // resumed with the bar down, it still is one
    read(32767, false);
    CHECK(read(32767, true) == 32767);
    CHECK(read(-32768, true) == -32768);
}

namespace {

GamepadGuitar::Settings TwoLanes(PadWhammy whammy = PadWhammy::kRightStickX) {
    return {.whammy = whammy, .two_lanes = true};
}
constexpr uint16_t kLeftLane = kFrets[kLeftLaneFret];
constexpr uint16_t kRightLane = kFrets[kRightLaneFret];
constexpr uint16_t kBothLanes = kLeftLane | kRightLane;

}

TEST_CASE("two lanes: any way on the d-pad is the left one, any face button the right one") {
    for (const uint16_t button : {xbox::kDpadUp, xbox::kDpadDown, xbox::kDpadLeft, xbox::kDpadRight}) {
        CHECK(Strums(TwoLanes(), 400, [&](int) { return Pad(button); }) ==
              std::vector<Strum>{{0, kLeftLane}});
    }
    for (const uint16_t button : {xbox::kButtonA, xbox::kButtonB, xbox::kButtonX, xbox::kButtonY}) {
        CHECK(Strums(TwoLanes(), 400, [&](int) { return Pad(button); }) ==
              std::vector<Strum>{{0, kRightLane}});
    }
}

TEST_CASE("two lanes: LB is no lane, and Back and Start stay what they are") {
    GamepadGuitar guitar;
    CHECK(guitar.Read(Pad(xbox::kLeftShoulder), TwoLanes(), true, t0) == Played(0));
    CHECK(guitar.Read(Pad(xbox::kBack | xbox::kStart), TwoLanes(), true, t0) ==
          Played(xbox::kBack | xbox::kStart));
}

TEST_CASE("two lanes: two thumbs a few ms apart both fret, and so do quick taps") {
    const auto held = Strums(TwoLanes(), 400, [](int ms) {
        return Pad(static_cast<uint16_t>(xbox::kDpadLeft | (ms >= 20 ? xbox::kButtonA : 0)));
    });
    CHECK(held == std::vector<Strum>{{0, kLeftLane}, {20, kBothLanes}});
    const auto tapped = Strums(TwoLanes(), 400, [](int ms) {
        return Pad(ms < 12 ? xbox::kDpadLeft : ms >= 20 && ms < 40 ? xbox::kButtonA : 0);
    });
    CHECK(tapped == std::vector<Strum>{{0, kLeftLane}, {20, kBothLanes}});
}

TEST_CASE("two lanes: a lane held on is let go for the other's note, until it's pressed again") {
    GamepadGuitar guitar;
    const auto frets = [&](int ms, uint16_t buttons) {
        return guitar.Read(Pad(buttons), TwoLanes(), true, t0 + std::chrono::milliseconds(ms)).buttons &
               ~kStrums;
    };
    frets(0, 0);
    CHECK(frets(4, xbox::kButtonA) == kRightLane);
    CHECK(frets(200, xbox::kButtonA) == kRightLane);
    CHECK(frets(204, xbox::kButtonA | xbox::kDpadLeft) == kLeftLane);
    CHECK(frets(400, xbox::kButtonA) == 0);
    CHECK(frets(404, 0) == 0);
    CHECK(frets(408, xbox::kButtonA) == kRightLane);
}

TEST_CASE("two lanes: fast alternating notes each strum their own lane") {
    // a note each 80 ms, each held into the next
    const auto at = [](int ms) {
        const int note = ms / 80;
        uint16_t buttons = note % 2 ? xbox::kButtonB : xbox::kDpadDown;
        if (note > 0 && ms % 80 < 20) buttons |= note % 2 ? xbox::kDpadDown : xbox::kButtonB;
        return Pad(buttons);
    };
    CHECK(Strums(TwoLanes(), 400, at) == std::vector<Strum>{{0, kLeftLane}, {80, kRightLane},
                                                            {160, kLeftLane}, {240, kRightLane},
                                                            {320, kLeftLane}});
}

TEST_CASE("two lanes: two buttons of a lane can take turns") {
    const auto at = [](int ms) {
        return Pad(static_cast<uint16_t>(xbox::kButtonA | (ms % 120 >= 60 ? xbox::kButtonB : 0)));
    };
    CHECK(Strums(TwoLanes(), 240, at) ==
          std::vector<Strum>{{0, kRightLane}, {60, kRightLane}, {180, kRightLane}});
}

TEST_CASE("two lanes: a stick plays its lane unless the whammy bar is on it") {
    const auto pushed = [](bool right, int16_t x) {
        return [=](int) {
            Gamepad360 pad = Pad(0);
            (right ? pad.thumb_rx : pad.thumb_lx) = x;
            return pad;
        };
    };
    CHECK(Strums(TwoLanes(), 200, pushed(false, -30000)) == std::vector<Strum>{{0, kLeftLane}});
    CHECK(Strums(TwoLanes(), 200, pushed(false, 9000)).empty());
    CHECK(Strums(TwoLanes(), 200, pushed(true, 30000)).empty());
    CHECK(Strums(TwoLanes(PadWhammy::kRightTrigger), 200, pushed(true, 30000)) ==
          std::vector<Strum>{{0, kRightLane}});
    CHECK(Strums(TwoLanes(PadWhammy::kLeftStickX), 200, pushed(false, 30000)).empty());

    GamepadGuitar guitar;
    Gamepad360 pad = Pad(xbox::kButtonA);
    pad.thumb_rx = 32767;
    CHECK(guitar.Read(pad, TwoLanes(), true, t0).thumb_rx == 32767);
}

TEST_CASE("two lanes: what's held as a song resumes isn't strummed, and menus are as ever") {
    GamepadGuitar guitar;
    const Gamepad360 pad = Pad(xbox::kButtonA | xbox::kDpadLeft);
    CHECK(guitar.Read(pad, TwoLanes(), false, t0) == pad);
    for (int ms = 0; ms < 200; ms += 4) {
        CHECK((guitar.Read(pad, TwoLanes(), true, t0 + std::chrono::milliseconds(ms)).buttons & kStrums) == 0);
    }
}

TEST_CASE("two lanes: in Blitz LB and RB change parts, once a press, and do nothing else") {
    GamepadGuitar::Settings blitz = TwoLanes();
    blitz.change_parts = true;
    GamepadGuitar guitar;
    int ms = 0;
    const auto read = [&](uint16_t buttons, const GamepadGuitar::Settings& settings) {
        return guitar.Read(Pad(buttons), settings, true, t0 + std::chrono::milliseconds(ms += 4)).buttons;
    };
    // held as the song starts, it doesn't count
    read(xbox::kRightShoulder, blitz);
    CHECK(guitar.TakePartSteps() == 0);
    read(0, blitz);
    CHECK(read(xbox::kRightShoulder, blitz) == 0);
    CHECK(read(xbox::kRightShoulder, blitz) == 0);
    CHECK(guitar.TakePartSteps() == 1);
    CHECK(guitar.TakePartSteps() == 0);
    read(xbox::kRightShoulder | xbox::kLeftShoulder, blitz);
    CHECK(guitar.TakePartSteps() == -1);
    // two presses between the game's looks are two parts
    for (const uint16_t buttons : {0, +xbox::kRightShoulder, 0, +xbox::kRightShoulder}) read(buttons, blitz);
    CHECK(guitar.TakePartSteps() == 2);
    // a lane pressed with it still plays
    read(0, blitz);
    CHECK((read(xbox::kLeftShoulder | xbox::kButtonA, blitz) & xbox::kButtonX) != 0);
    CHECK(guitar.TakePartSteps() == -1);
    // and out of Blitz they're nothing to do with parts
    read(0, TwoLanes());
    read(xbox::kRightShoulder, TwoLanes());
    CHECK(guitar.TakePartSteps() == 0);
}
