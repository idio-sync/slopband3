// Checks guitars with a hexaphonic MIDI pickup played as RB3's Pro Guitar
// (src/Input/midi_guitar.cpp): channels to strings, notes to frets, the
// minimum sound, re-strums kept off the velocity the game last read, pitch
// bend left alone, open strings as menu buttons and a strum as Start, the
// overdrive pedal, and the channel and tuning lists. Also what a hex pickup's
// tracking glitches come out as: they pass through as played, unfiltered.

#include <doctest/doctest.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include "src/Input/midi_guitar.h"

using namespace band3::input;
using namespace band3::input::midi_guitar;
using namespace std::chrono_literals;

namespace {

const Clock::time_point t0{};

constexpr Mode kPlaying = Mode::kPlaying;
constexpr Mode kMenus = Mode::kMenus;

// standard tuning's open notes, low E first
constexpr uint8_t kOpen[kStringCount] = {40, 45, 50, 55, 59, 64};

// the default channels: high E on channel 1 (0), low E on 6 (5)
uint8_t Channel(int string) { return static_cast<uint8_t>(5 - string); }

std::array<uint8_t, 3> Strike(int string, int fret, uint8_t velocity = 100) {
    return {static_cast<uint8_t>(0x90 | Channel(string)),
            static_cast<uint8_t>(kOpen[string] + fret), velocity};
}

std::array<uint8_t, 3> Release(int string, int fret) {
    return {static_cast<uint8_t>(0x80 | Channel(string)),
            static_cast<uint8_t>(kOpen[string] + fret), 64};
}

std::array<uint8_t, 3> Control(uint8_t controller, uint8_t value) {
    return {0xB0, controller, value};
}

std::array<uint8_t, 3> PitchBend(int string, uint16_t value) {
    return {static_cast<uint8_t>(0xE0 | Channel(string)), static_cast<uint8_t>(value & 0x7F),
            static_cast<uint8_t>(value >> 7)};
}

std::string What(const std::optional<Event>& event) { return event ? event->what : "(none)"; }

bool AnyNav(const NavInputs& n) {
    return n.a || n.b || n.x || n.y || n.start || n.back || n.dpad_up || n.dpad_down ||
           n.dpad_left || n.dpad_right;
}

}

TEST_CASE("midi guitar: each string's channel and open note give its fret") {
    Guitar guitar({});
    CHECK(What(guitar.Receive(Strike(kStringA, 7), t0, kPlaying)) == "A, fret 7");
    CHECK(What(guitar.Receive(Strike(kStringLowE, 0, 90), t0, kPlaying)) == "low E open");
    CHECK(What(guitar.Receive(Strike(kStringHighE, 22, 50), t0, kPlaying)) == "high E, fret 22");

    const ProGuitarInputs in = guitar.State(t0 + 1ms, kPlaying);
    CHECK(in.frets[kStringA] == 7);
    CHECK(in.velocities[kStringA] == 100);
    CHECK(in.frets[kStringLowE] == 0);
    CHECK(in.velocities[kStringLowE] == 90);
    CHECK(in.frets[kStringHighE] == 22);
    CHECK(in.velocities[kStringHighE] == 50);
    CHECK(in.velocities[kStringD] == 0);
    CHECK_FALSE(AnyNav(in.nav));
}

TEST_CASE("midi guitar: notes off the neck or on no string's channel are dropped") {
    Guitar guitar({});
    // E2 is the low E's open note, so D#2 is below it
    CHECK(What(guitar.Receive(std::array<uint8_t, 3>{0x95, 39, 100}, t0, kPlaying))
              .starts_with("below the low E string's open note"));
    CHECK(What(guitar.Receive(Strike(kStringG, 23), t0, kPlaying)) ==
          "past fret 22 on the G string");
    CHECK(What(guitar.Receive(std::array<uint8_t, 3>{0x99, 60, 100}, t0, kPlaying)) ==
          "channel 10 plays no string");
    const ProGuitarInputs in = guitar.State(t0 + 1ms, kPlaying);
    for (int s = 0; s < kStringCount; s++) CHECK(in.velocities[s] == 0);
}

TEST_CASE("midi guitar: a string sounds until its note-off, and at least 30 ms") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringD, 5), t0, kPlaying);
    // let go at once: still sounding for the next read
    guitar.Receive(Release(kStringD, 5), t0 + 1ms, kPlaying);
    CHECK(guitar.State(t0 + 20ms, kPlaying).velocities[kStringD] == 100);
    const ProGuitarInputs later = guitar.State(t0 + 31ms, kPlaying);
    CHECK(later.velocities[kStringD] == 0);
    // a silent string keeps its fret, as a real one does
    CHECK(later.frets[kStringD] == 5);

    // held: it sounds as long as it rings
    guitar.Receive(Strike(kStringD, 3, 80), t0 + 100ms, kPlaying);
    CHECK(guitar.State(t0 + 2s, kPlaying).velocities[kStringD] == 80);
    guitar.Receive(Release(kStringD, 3), t0 + 2s, kPlaying);
    CHECK(guitar.State(t0 + 2s + 1ms, kPlaying).velocities[kStringD] == 0);
}

TEST_CASE("midi guitar: a re-strum at the velocity the game read is one off it") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringG, 2, 100), t0, kPlaying);
    CHECK(guitar.State(t0 + 1ms, kPlaying).velocities[kStringG] == 100);
    // struck again while it rings, as hard: RB3 strums only on a change
    guitar.Receive(Strike(kStringG, 2, 100), t0 + 50ms, kPlaying);
    CHECK(guitar.State(t0 + 51ms, kPlaying).velocities[kStringG] == 99);
    // and again: 100 is a change from 99
    guitar.Receive(Strike(kStringG, 2, 100), t0 + 100ms, kPlaying);
    CHECK(guitar.State(t0 + 101ms, kPlaying).velocities[kStringG] == 100);
    // velocity 1 goes up rather than to 0, which is silence
    guitar.Receive(Strike(kStringB, 0, 1), t0, kPlaying);
    CHECK(guitar.State(t0 + 1ms, kPlaying).velocities[kStringB] == 1);
    guitar.Receive(Strike(kStringB, 0, 1), t0 + 50ms, kPlaying);
    CHECK(guitar.State(t0 + 51ms, kPlaying).velocities[kStringB] == 2);
    // after a silence the game read, the same velocity is a change already
    guitar.Receive(Strike(kStringA, 4, 70), t0, kPlaying);
    guitar.Receive(Release(kStringA, 4), t0 + 10ms, kPlaying);
    CHECK(guitar.State(t0 + 40ms, kPlaying).velocities[kStringA] == 0);
    guitar.Receive(Strike(kStringA, 4, 70), t0 + 60ms, kPlaying);
    CHECK(guitar.State(t0 + 61ms, kPlaying).velocities[kStringA] == 70);
}

TEST_CASE("midi guitar: a hammer-on's late note-off for the old note doesn't silence the new") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringB, 5), t0, kPlaying);
    guitar.Receive(Strike(kStringB, 7, 60), t0 + 40ms, kPlaying);
    guitar.Receive(Release(kStringB, 5), t0 + 45ms, kPlaying);
    const ProGuitarInputs in = guitar.State(t0 + 200ms, kPlaying);
    CHECK(in.frets[kStringB] == 7);
    CHECK(in.velocities[kStringB] == 60);
}

TEST_CASE("midi guitar: pitch bend never moves a fret") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringG, 7), t0, kPlaying);
    for (uint16_t bend = 0x2000; bend < 0x3FFF; bend += 0x100) {
        CHECK_FALSE(guitar.Receive(PitchBend(kStringG, bend), t0 + 1ms, kPlaying));
        const ProGuitarInputs in = guitar.State(t0 + 2ms, kPlaying);
        CHECK(in.frets[kStringG] == 7);
        CHECK(in.velocities[kStringG] == 100);
    }
}

TEST_CASE("midi guitar: hex pickup glitches pass through as played") {
    Guitar guitar({});
    // a ghost note on the attack, a fret off, then the real one: both reach
    // the game, the real one last
    CHECK(What(guitar.Receive(Strike(kStringA, 6, 30), t0, kPlaying)) == "A, fret 6");
    CHECK(What(guitar.Receive(Strike(kStringA, 7, 100), t0 + 3ms, kPlaying)) == "A, fret 7");
    ProGuitarInputs in = guitar.State(t0 + 4ms, kPlaying);
    CHECK(in.frets[kStringA] == 7);
    CHECK(in.velocities[kStringA] == 100);
    // an octave jump: fret 7 tracked as 19, and back
    guitar.Receive(Strike(kStringA, 19, 90), t0 + 100ms, kPlaying);
    CHECK(guitar.State(t0 + 101ms, kPlaying).frets[kStringA] == 19);
    guitar.Receive(Strike(kStringA, 7, 90), t0 + 110ms, kPlaying);
    in = guitar.State(t0 + 111ms, kPlaying);
    CHECK(in.frets[kStringA] == 7);
    // one off the 90 the game read, so it's a strum of its own
    CHECK(in.velocities[kStringA] == 89);
    // an octave down off the neck is dropped, and the string rings on
    CHECK(What(guitar.Receive(std::array<uint8_t, 3>{0x94, 40, 90}, t0 + 120ms, kPlaying))
              .starts_with("below"));
    in = guitar.State(t0 + 121ms, kPlaying);
    CHECK(in.frets[kStringA] == 7);
    CHECK(in.velocities[kStringA] == 89);
}

TEST_CASE("midi guitar: in menus open strings are buttons once the strum window passes") {
    Guitar guitar({});
    CHECK_FALSE(guitar.Receive(Strike(kStringA, 0), t0, kMenus));
    // waiting to see whether a strum follows
    ProGuitarInputs in = guitar.State(t0 + 20ms, kMenus);
    CHECK_FALSE(in.nav.dpad_up);
    CHECK(guitar.TakeTimedEvents().empty());
    in = guitar.State(t0 + 40ms, kMenus);
    CHECK(in.nav.dpad_up);
    // no string sounds in menus
    CHECK(in.velocities[kStringA] == 0);
    const auto events = guitar.TakeTimedEvents();
    REQUIRE(events.size() == 1);
    CHECK(events[0].what == "Up");
    CHECK(events[0].message == Strike(kStringA, 0));
    // a tap of 100 ms, though the string rings on
    CHECK(guitar.State(t0 + 139ms, kMenus).nav.dpad_up);
    CHECK_FALSE(guitar.State(t0 + 141ms, kMenus).nav.dpad_up);

    // each open string's button
    struct Case {
        int string;
        bool NavInputs::*button;
        const char* name;
    };
    const Case cases[] = {{kStringLowE, &NavInputs::dpad_down, "Down"},
                          {kStringD, &NavInputs::dpad_left, "Left"},
                          {kStringG, &NavInputs::dpad_right, "Right"},
                          {kStringB, &NavInputs::b, "B"},
                          {kStringHighE, &NavInputs::a, "A"}};
    auto t = t0 + 1s;
    for (const Case& c : cases) {
        guitar.Receive(Strike(c.string, 0), t, kMenus);
        CHECK(guitar.State(t + 50ms, kMenus).nav.*c.button);
        const auto timed = guitar.TakeTimedEvents();
        REQUIRE(timed.size() == 1);
        CHECK(timed[0].what == c.name);
        t += 1s;
    }
}

TEST_CASE("midi guitar: four open strings within 40 ms are a strum, which is Start alone") {
    Guitar guitar({});
    CHECK_FALSE(guitar.Receive(Strike(kStringLowE, 0), t0, kMenus));
    CHECK_FALSE(guitar.Receive(Strike(kStringA, 0), t0 + 5ms, kMenus));
    CHECK_FALSE(guitar.Receive(Strike(kStringD, 0), t0 + 10ms, kMenus));
    CHECK(What(guitar.Receive(Strike(kStringG, 0), t0 + 15ms, kMenus)) == "Start (strum)");
    // the strum's last strings, even past the window, are part of it
    CHECK(What(guitar.Receive(Strike(kStringB, 0), t0 + 45ms, kMenus)) == "part of the strum");
    CHECK(What(guitar.Receive(Strike(kStringHighE, 0), t0 + 60ms, kMenus)) ==
          "part of the strum");
    const ProGuitarInputs in = guitar.State(t0 + 70ms, kMenus);
    CHECK(in.nav.start);
    CHECK_FALSE(in.nav.dpad_down);
    CHECK_FALSE(in.nav.dpad_up);
    CHECK_FALSE(in.nav.a);
    CHECK_FALSE(in.nav.b);
    CHECK(guitar.TakeTimedEvents().empty());
    CHECK_FALSE(guitar.State(t0 + 116ms, kMenus).nav.start);
    // past the tail, a pluck is a button again
    guitar.Receive(Strike(kStringHighE, 0), t0 + 300ms, kMenus);
    CHECK(guitar.State(t0 + 350ms, kMenus).nav.a);
}

TEST_CASE("midi guitar: two plucks inside the window press both; one string twice counts once") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringA, 0), t0, kMenus);
    guitar.Receive(Strike(kStringA, 0), t0 + 5ms, kMenus);
    guitar.Receive(Strike(kStringLowE, 0), t0 + 10ms, kMenus);
    const ProGuitarInputs in = guitar.State(t0 + 45ms, kMenus);
    CHECK(in.nav.dpad_up);
    CHECK(in.nav.dpad_down);
    CHECK(guitar.TakeTimedEvents().size() == 2);
}

TEST_CASE("midi guitar: fretted notes do nothing in menus") {
    Guitar guitar({});
    CHECK(What(guitar.Receive(Strike(kStringA, 3), t0, kMenus)) == "fretted: nothing in menus");
    const ProGuitarInputs in = guitar.State(t0 + 100ms, kMenus);
    CHECK_FALSE(AnyNav(in.nav));
    CHECK(in.velocities[kStringA] == 0);
    CHECK(guitar.TakeTimedEvents().empty());
}

TEST_CASE("midi guitar: a note keeps the meaning of its note-on across a mode change") {
    Guitar guitar({});
    // rung in the song, it sounds on into the menus until its note-off
    guitar.Receive(Strike(kStringD, 0), t0, kPlaying);
    ProGuitarInputs in = guitar.State(t0 + 100ms, kMenus);
    CHECK(in.velocities[kStringD] == 100);
    CHECK_FALSE(in.nav.dpad_left);
    guitar.Receive(Release(kStringD, 0), t0 + 200ms, kMenus);
    CHECK(guitar.State(t0 + 231ms, kMenus).velocities[kStringD] == 0);

    // plucked in the menus, it doesn't start sounding when the song starts
    guitar.Receive(Strike(kStringG, 0), t0 + 1s, kMenus);
    in = guitar.State(t0 + 1s + 50ms, kPlaying);
    CHECK(in.velocities[kStringG] == 0);
    CHECK(in.nav.dpad_right);
}

TEST_CASE("midi guitar: the overdrive pedal holds Back in a song, nothing in menus") {
    Guitar guitar({});
    CHECK(What(guitar.Receive(Control(64, 127), t0, kPlaying)) == "overdrive pedal down");
    CHECK(guitar.pedal_down());
    CHECK(guitar.State(t0 + 1ms, kPlaying).nav.back);
    CHECK_FALSE(guitar.State(t0 + 1ms, kMenus).nav.back);
    // the same position again says nothing
    CHECK_FALSE(guitar.Receive(Control(64, 100), t0, kPlaying));
    CHECK(What(guitar.Receive(Control(64, 0), t0, kPlaying)) == "overdrive pedal up");
    CHECK_FALSE(guitar.State(t0 + 2ms, kPlaying).nav.back);
    // other controllers do nothing
    CHECK_FALSE(guitar.Receive(Control(1, 127), t0, kPlaying));
    CHECK_FALSE(guitar.State(t0 + 3ms, kPlaying).nav.back);
}

TEST_CASE("midi guitar: another controller, and an inverted pedal") {
    Settings settings;
    settings.overdrive_cc = 4;
    settings.invert_pedal = true;
    Guitar guitar(settings);
    CHECK_FALSE(guitar.Receive(Control(64, 0), t0, kPlaying));
    // inverted: down below half way
    CHECK_FALSE(guitar.Receive(Control(4, 127), t0, kPlaying));
    CHECK_FALSE(guitar.State(t0 + 1ms, kPlaying).nav.back);
    CHECK(What(guitar.Receive(Control(4, 0), t0, kPlaying)) == "overdrive pedal down");
    CHECK(guitar.State(t0 + 1ms, kPlaying).nav.back);
}

TEST_CASE("midi guitar: other channels and tunings, and a bass") {
    Settings settings;
    // low E on channel 1 up to high E on 6, and drop D
    settings.channels = {0, 1, 2, 3, 4, 5};
    settings.open_notes = {38, 45, 50, 55, 59, 64};
    Guitar guitar(settings);
    CHECK(What(guitar.Receive(std::array<uint8_t, 3>{0x90, 38, 100}, t0, kPlaying)) ==
          "low E open");
    CHECK(What(guitar.Receive(std::array<uint8_t, 3>{0x95, 67, 100}, t0, kPlaying)) ==
          "high E, fret 3");

    // a 4-string bass numbered from G, with no B or high E
    Settings bass;
    bass.channels = {3, 2, 1, 0, kNoChannel, kNoChannel};
    bass.open_notes = {28, 33, 38, 43, 48, 53};
    Guitar four(bass);
    CHECK(What(four.Receive(std::array<uint8_t, 3>{0x93, 31, 100}, t0, kPlaying)) ==
          "low E, fret 3");
    CHECK(What(four.Receive(std::array<uint8_t, 3>{0x90, 43, 100}, t0, kPlaying)) == "G open");
    CHECK(What(four.Receive(std::array<uint8_t, 3>{0x94, 60, 100}, t0, kPlaying)) ==
          "channel 5 plays no string");
}

TEST_CASE("midi guitar: new channels or tuning silence every string") {
    Guitar guitar({});
    guitar.Receive(Strike(kStringA, 5), t0, kPlaying);
    Settings same = guitar.settings();
    same.overdrive_cc = 10;
    guitar.SetSettings(same);
    CHECK(guitar.State(t0 + 1ms, kPlaying).velocities[kStringA] == 100);
    Settings retuned = same;
    retuned.open_notes[kStringA] = 44;
    guitar.SetSettings(retuned);
    CHECK(guitar.State(t0 + 2ms, kPlaying).velocities[kStringA] == 0);
}

TEST_CASE("midi guitar: note names and numbers") {
    CHECK(ParseNote("E2") == 40);
    CHECK(ParseNote("e2") == 40);
    CHECK(ParseNote("A2") == 45);
    CHECK(ParseNote("F#3") == 54);
    CHECK(ParseNote("Bb1") == 34);
    CHECK(ParseNote("bb1") == 34);
    CHECK(ParseNote("C-1") == 0);
    CHECK(ParseNote("G9") == 127);
    CHECK(ParseNote("40") == 40);
    CHECK(ParseNote("127") == 127);
    CHECK_FALSE(ParseNote("128"));
    CHECK_FALSE(ParseNote("G#9"));
    CHECK_FALSE(ParseNote("H2"));
    CHECK_FALSE(ParseNote("E"));
    CHECK_FALSE(ParseNote(""));
}

TEST_CASE("midi guitar: the channel and tuning lists") {
    CHECK(ParseChannels("6 5 4 3 2 1") == std::array<uint8_t, kStringCount>{5, 4, 3, 2, 1, 0});
    CHECK(ParseChannels("1,2,3, 4,5,6") == std::array<uint8_t, kStringCount>{0, 1, 2, 3, 4, 5});
    CHECK(ParseChannels("4 3 2 1 - 0") ==
          std::array<uint8_t, kStringCount>{3, 2, 1, 0, kNoChannel, kNoChannel});
    CHECK(ParseChannels(" 16 15 14 13 12 11 ") ==
          std::array<uint8_t, kStringCount>{15, 14, 13, 12, 11, 10});
    CHECK_FALSE(ParseChannels("6 5 4 3 2"));
    CHECK_FALSE(ParseChannels("6 5 4 3 2 1 7"));
    CHECK_FALSE(ParseChannels("6 5 4 3 2 17"));
    CHECK_FALSE(ParseChannels("6 5 4 3 2 x"));
    CHECK_FALSE(ParseChannels(""));

    CHECK(ParseTuning("E2 A2 D3 G3 B3 E4") ==
          std::array<uint8_t, kStringCount>{40, 45, 50, 55, 59, 64});
    CHECK(ParseTuning("38, 45, 50, 55, 59, 64") ==
          std::array<uint8_t, kStringCount>{38, 45, 50, 55, 59, 64});
    CHECK(ParseTuning("E1 A1 D2 G2 C3 F3") ==
          std::array<uint8_t, kStringCount>{28, 33, 38, 43, 48, 53});
    CHECK_FALSE(ParseTuning("E2 A2 D3 G3 B3"));
    CHECK_FALSE(ParseTuning("E2 A2 D3 G3 B3 X4"));

    CHECK(StringName(kStringLowE) == std::string("low E"));
    CHECK(StringName(kStringHighE) == std::string("high E"));
}
