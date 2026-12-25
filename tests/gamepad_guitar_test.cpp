// Checks a gamepad's frets and strums in a song (src/Input/gamepad_guitar.h):
// the default buttons change nothing, others fret in their place, and
// gamepad_auto_strum strums each fret once, a chord's together.

#include <doctest/doctest.h>
#include <chrono>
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

// L1, L2, R1, R2 and Cross, as issue #9 asks for
GamepadGuitar::Settings Shoulders(bool auto_strum = false) {
    return {.frets = {PadButton::kLeftBumper, PadButton::kLeftTrigger, PadButton::kRightBumper,
                      PadButton::kRightTrigger, PadButton::kA},
            .auto_strum = auto_strum};
}

GamepadGuitar::Settings AutoStrum() { return {.auto_strum = true}; }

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

TEST_CASE("the default settings leave every read as it is") {
    GamepadGuitar guitar;
    for (int buttons = 0; buttons < 0x10000; buttons += 0x11) {
        Gamepad360 pad = Pad(static_cast<uint16_t>(buttons), static_cast<uint8_t>(buttons), 255);
        pad.thumb_rx = -1234;
        pad.thumb_ly = 30000;
        pad.thumb_ry = static_cast<int16_t>(buttons - 0x8000);
        CHECK(guitar.Read(pad, {}, true, t0) == pad);
    }
}

TEST_CASE("other buttons fret in a song, and do nothing else") {
    GamepadGuitar guitar;
    const auto settings = Shoulders();
    CHECK(guitar.Read(Pad(xbox::kLeftShoulder), settings, true, t0) == Pad(kFrets[kGreen]));
    CHECK(guitar.Read(Pad(0, 255), settings, true, t0) == Pad(kFrets[kRed]));
    CHECK(guitar.Read(Pad(xbox::kRightShoulder), settings, true, t0) == Pad(kFrets[kYellow]));
    CHECK(guitar.Read(Pad(0, 0, 255), settings, true, t0) == Pad(kFrets[kBlue]));
    CHECK(guitar.Read(Pad(xbox::kButtonA), settings, true, t0) == Pad(kFrets[kOrange]));
    // the usual frets' buttons no longer fret; the rest are untouched
    CHECK(guitar.Read(Pad(xbox::kButtonB | xbox::kButtonX | xbox::kButtonY), settings, true, t0) == Pad(0));
    const uint16_t rest = xbox::kStart | xbox::kBack | kStrums;
    CHECK(guitar.Read(Pad(rest), settings, true, t0) == Pad(rest));
}

TEST_CASE("a fret on the d-pad doesn't strum") {
    GamepadGuitar guitar;
    GamepadGuitar::Settings settings;
    settings.frets[kGreen] = PadButton::kDpadUp;
    CHECK(guitar.Read(Pad(xbox::kDpadUp), settings, true, t0) == Pad(kFrets[kGreen]));
}

TEST_CASE("outside a song the pad is as it is") {
    GamepadGuitar guitar;
    const Gamepad360 pad = Pad(xbox::kButtonA | xbox::kLeftShoulder, 255, 255);
    CHECK(guitar.Read(pad, Shoulders(true), false, t0) == pad);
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

TEST_CASE("a fret is strummed once, after the delay, however long it's held") {
    CHECK(Strums(AutoStrum(), 1000, [](int) { return Pad(kFrets[kGreen]); }) ==
          std::vector<Strum>{{20, kFrets[kGreen]}});
}

TEST_CASE("a chord's frets a few ms apart are one strum") {
    const auto at = [](int ms) {
        return Pad(static_cast<uint16_t>(kFrets[kGreen] | (ms >= 12 ? kFrets[kYellow] : 0)));
    };
    CHECK(Strums(AutoStrum(), 400, at) ==
          std::vector<Strum>{{20, static_cast<uint16_t>(kFrets[kGreen] | kFrets[kYellow])}});
}

TEST_CASE("a tap shorter than the delay still frets its strum") {
    CHECK(Strums(AutoStrum(), 400, [](int ms) { return Pad(ms < 8 ? kFrets[kRed] : 0); }) ==
          std::vector<Strum>{{20, kFrets[kRed]}});
}

TEST_CASE("a fast run strums each note, on its own fret") {
    // a note each 60 ms, held for half of it
    const auto at = [](int ms) { return Pad(ms % 60 < 30 ? kFrets[ms / 60 % 5] : 0); };
    CHECK(Strums(AutoStrum(), 300, at) == std::vector<Strum>{{20, kFrets[0]}, {80, kFrets[1]},
                                                             {140, kFrets[2]}, {200, kFrets[3]},
                                                             {260, kFrets[4]}});
}

TEST_CASE("letting a fret go doesn't strum the one under it") {
    const auto at = [](int ms) {
        return Pad(static_cast<uint16_t>(kFrets[kGreen] | (ms >= 100 && ms < 200 ? kFrets[kRed] : 0)));
    };
    const auto strums = Strums(AutoStrum(), 400, at);
    REQUIRE(strums.size() == 2);
    CHECK(strums[1].ms == 120);
}

TEST_CASE("the new buttons strum too") {
    CHECK(Strums(Shoulders(true), 200, [](int) { return Pad(xbox::kLeftShoulder, 255); }) ==
          std::vector<Strum>{{20, static_cast<uint16_t>(kFrets[kGreen] | kFrets[kRed])}});
}

TEST_CASE("the frets held as a song resumes aren't strummed") {
    GamepadGuitar guitar;
    const Gamepad360 pad = Pad(kFrets[kGreen]);
    guitar.Read(pad, AutoStrum(), false, t0);
    for (int ms = 0; ms < 200; ms += 4) {
        CHECK(guitar.Read(pad, AutoStrum(), true, t0 + std::chrono::milliseconds(ms)) == pad);
    }
}

TEST_CASE("the d-pad still strums with auto strum on") {
    GamepadGuitar guitar;
    CHECK(guitar.Read(Pad(xbox::kDpadDown), AutoStrum(), true, t0) == Pad(xbox::kDpadDown));
}

TEST_CASE("the strum on other buttons: they do nothing else, and the d-pad stops strumming") {
    GamepadGuitar guitar;
    auto settings = Shoulders();
    settings.strum_up = PadButton::kY;
    settings.strum_down = PadButton::kB;
    CHECK(guitar.Read(Pad(xbox::kButtonY), settings, true, t0) == Pad(xbox::kDpadUp));
    CHECK(guitar.Read(Pad(xbox::kButtonB | xbox::kLeftShoulder), settings, true, t0) ==
          Pad(xbox::kDpadDown | kFrets[kGreen]));
    CHECK(guitar.Read(Pad(kStrums), settings, true, t0) == Pad(0));
    CHECK(guitar.Read(Pad(kStrums), settings, false, t0) == Pad(kStrums));
}

TEST_CASE("the strum on a stick, which stays put at its edge and leaves the whammy") {
    GamepadGuitar guitar;
    GamepadGuitar::Settings settings;
    settings.strum_up = PadButton::kRightStickUp;
    settings.strum_down = PadButton::kRightStickDown;
    const auto read = [&](int16_t y) {
        Gamepad360 pad = Pad(0);
        pad.thumb_rx = 5000;
        pad.thumb_ry = y;
        const Gamepad360 out = guitar.Read(pad, settings, true, t0);
        CHECK(out.thumb_rx == 5000);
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
    CHECK(guitar.Read(Pad(xbox::kButtonA), settings, true, t0) == Pad(kFrets[kGreen]));
}
