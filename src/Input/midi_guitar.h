#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "instruments.h"
#include "midi_keys.h"

// A guitar with a hexaphonic MIDI pickup (Fishman TriplePlay, a Roland GK
// pickup into a GK-to-MIDI converter), played as RB3's Pro Guitar. Experimental:
// written and tested without such a guitar. The pickup must send each string on
// its own channel ("mono mode"); one channel for every string can't be told
// apart.
//
// - Strings. Each string has a channel and an open note (Settings): a note-on
//   on a string's channel frets it at the note less the open note, sounding at
//   the note's velocity until its note-off. A note below the open note or past
//   fret 22 is dropped. Pitch bend is ignored, so a bend never moves a fret.
// - A strum is a velocity that changes: RB3 strums a string only when the
//   velocity it reads changes (UsbMidiGuitar::Poll), so a note-on at the
//   velocity the game last read is reported one off it. Each note sounds at
//   least 30 ms however soon its note-off comes, so a game read (about once a
//   frame) sees it.
// - Menus. Outside a song (or with it paused) no string sounds; open strings
//   plucked alone are buttons: low E Down, A Up, D Left, G Right, B B, high E
//   A. Four or more open strings within 40 ms are a strum, which presses Start
//   and nothing else; the strings that ring on for 150 ms after are part of it.
//   So a lone pluck's button waits 40 ms, to see whether a strum follows.
//   Fretted notes do nothing in menus. A button is a tap of 100 ms however long
//   the string rings (a held d-pad would scroll on).
// - Each note's meaning is fixed at its note-on: a string ringing from the
//   menus into a song doesn't start sounding, nor a sounding one turn into a
//   button.
// - Overdrive. A pedal (Settings::overdrive_cc, 64 = sustain) at least half way
//   down holds Back in a song, which deploys overdrive; in menus it does
//   nothing. invert_pedal is for a footswitch that reads down when it's up.
// - Pause comes from another controller: RB3 pauses for any player's Start.
//
// Time is passed in rather than read, so this is testable; the MIDI driver
// (midi_guitar_driver.h) feeds it messages and asks for the state.

namespace band3::input::midi_guitar {

using Clock = std::chrono::steady_clock;
using Mode = midi_keys::Mode;

// a string no channel plays
inline constexpr uint8_t kNoChannel = 0xFF;

struct Settings {
    // each string's MIDI channel, 0-15 (MIDI's channel 1 is 0), low E first;
    // kNoChannel for none. A hex pickup's string 1, high E, is channel 1.
    std::array<uint8_t, kStringCount> channels{5, 4, 3, 2, 1, 0};
    // each string's open note, low E first: standard tuning, E2 A2 D3 G3 B3 E4
    std::array<uint8_t, kStringCount> open_notes{40, 45, 50, 55, 59, 64};
    // the controller that deploys overdrive (64, the sustain pedal)
    uint8_t overdrive_cc = 64;
    // the pedal reads down below half way rather than above
    bool invert_pedal = false;

    bool operator==(const Settings&) const = default;
};

// what a received message (or a menu pluck it waited on) did, for the
// Instrument Lab and the launcher
struct Event {
    std::array<uint8_t, 3> message{};
    // "A string, fret 5", "low E open", "Up", "Start (strum)", "part of the
    // strum", "fretted: nothing in menus", "below the A string's open note",
    // "past fret 22", "channel 9 plays no string", "overdrive pedal down"...
    std::string what;
};

class Guitar {
public:
    explicit Guitar(const Settings& settings);

    // One MIDI message received at `now`, in `mode`, which decides what a
    // note-on means. Returns what it did: each note-on and the pedal moving.
    // Note-offs and other messages return nothing.
    std::optional<Event> Receive(std::span<const uint8_t> message, Clock::time_point now,
                                 Mode mode);

    // What the guitar is playing at `now`, as the game reads it: the velocities
    // it returns are those the next note-on is kept off. `mode` decides whether
    // the pedal holds Back.
    ProGuitarInputs State(Clock::time_point now, Mode mode);

    // the menu plucks that waited out the strum window, once, after the
    // Receive or State call that let them go
    std::vector<Event> TakeTimedEvents();

    // Changes the settings from here on. New channels or open notes silence
    // every string at once: their note-offs would land on other strings.
    void SetSettings(const Settings& settings);

    const Settings& settings() const { return settings_; }
    bool pedal_down() const { return pedal_; }

private:
    // what a string's note does, fixed at its note-on
    enum class Meaning : uint8_t { kNone, kSounds, kMenu };

    // a menu button's tap
    enum Button { kDown, kUp, kLeft, kRight, kB, kA, kStart, kButtonCount };

    struct String {
        Meaning meaning = Meaning::kNone;
        // the note sounding it, whose note-off silences it
        uint8_t note = 0;
        uint8_t fret = 0;
        uint8_t velocity = 0;
        // between its note-on and note-off
        bool held = false;
        // the latest note-on, which it sounds at least 30 ms after
        Clock::time_point last_on{};
        // the velocity the game last read
        uint8_t reported = 0;
    };

    // a lone open-string pluck in menus, waiting out the strum window
    struct Pluck {
        int string = 0;
        std::array<uint8_t, 3> message{};
    };

    void Resolve(Clock::time_point now);
    std::optional<int> StringOf(uint8_t channel) const;

    Settings settings_;
    std::array<String, kStringCount> strings_{};
    std::array<Clock::time_point, kButtonCount> button_until_{};
    // the plucks since the window opened, one per string at most
    std::vector<Pluck> plucks_;
    Clock::time_point window_start_{};
    // a strum fired: open strings until then are its tail
    Clock::time_point strum_tail_until_{};
    bool pedal_ = false;
    std::vector<Event> timed_events_;
};

// "low E", "A", "D", "G", "B", "high E"
const char* StringName(int string);

// Six channels, low E first, as midi_guitar_channels holds them: 1-16, or
// "-" (or 0) for a string no channel plays, apart by spaces or commas
// ("6 5 4 3 2 1"). nullopt when it isn't six of those.
std::optional<std::array<uint8_t, kStringCount>> ParseChannels(std::string_view text);

// Six open notes, low E first, as midi_guitar_tuning holds them: MIDI note
// numbers or names in scientific pitch with # or b ("E2 A2 D3 G3 B3 E4",
// "40 45 50 55 59 64", "D2 A2 D3 G3 B3 E4"). nullopt when it isn't six of
// those.
std::optional<std::array<uint8_t, kStringCount>> ParseTuning(std::string_view text);

// A note's number from its name ("E2" 40, "F#3" 54, "Bb1" 34, "C-1" 0), or
// from its number ("40"); nullopt for anything else or past 0-127.
std::optional<uint8_t> ParseNote(std::string_view text);

}
