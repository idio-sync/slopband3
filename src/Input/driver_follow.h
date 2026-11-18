#pragma once
#include <chrono>
#include <cstdint>
#include <string>

#include "restart_debounce.h"

// Which of band3's instrument drivers to restart for the settings the
// launcher changed (rexglue 0.11: SeatDriver::FollowDriverSettings), as
// v0.10's input_system did. Pure, so the unit tests can check it; time is
// passed in.

namespace band3::input {

// what the MIDI drums driver reads from the settings only when it starts, so
// a change restarts it
struct MidiConfig {
    bool enabled = false;
    std::string device;
    std::string notes;
    bool operator==(const MidiConfig&) const = default;
};

// what a running MIDI drums driver follows as it changes
// (UpdateMidiDrumsSettings): the launcher's Minimum velocity slider changes it
// every frame of a drag, which mustn't reopen the kit each time
struct MidiLive {
    int32_t pulse_ms = 0;
    int32_t min_velocity = 0;
    bool combos = false;
    bool operator==(const MidiLive&) const = default;
};

// what the MIDI keyboard driver reads from the settings only when it starts,
// so a change restarts it. It reads midi_keys_base_note as it plays.
struct MidiKeysConfig {
    bool enabled = false;
    std::string device;
    bool operator==(const MidiKeysConfig&) const = default;
};

// what the MIDI guitar driver reads from the settings only when it starts, so
// a change restarts it. It reads the channels, tuning and pedal as it plays.
struct MidiGuitarConfig {
    bool enabled = false;
    std::string device;
    std::string pedal_device;
    bool operator==(const MidiGuitarConfig&) const = default;
};

// all of the above, with hid_instruments
struct InstrumentDriverSettings {
    bool hid = false;
    MidiConfig midi;
    MidiLive live;
    MidiKeysConfig keys;
    MidiGuitarConfig guitar;
};

// which drivers to restart now; `live`: hand the running MIDI drums driver its
// live settings (UpdateMidiDrumsSettings)
struct DriverRestarts {
    bool hid = false;
    bool midi = false;
    bool keys = false;
    bool guitar = false;
    bool live = false;
    bool any() const { return hid || midi || keys || guitar || live; }
};

class DriverFollower {
public:
    using Clock = std::chrono::steady_clock;
    // how long the MIDI settings stay the same before their driver restarts:
    // a dropdown clicked through, or a port typed, opens the device once
    static constexpr std::chrono::milliseconds kMidiSettle{300};

    // `started`: the settings the drivers started with
    explicit DriverFollower(const InstrumentDriverSettings& started) : running_(started) {}

    // Once a frame, with the settings as they are at `now`: the drivers to
    // restart (or update) now, which are taken as running `wanted` from here.
    // hid_instruments is a checkbox, which changes once a click, so the HID
    // driver restarts at once; a MIDI driver once its settings have settled.
    DriverRestarts Due(const InstrumentDriverSettings& wanted, Clock::time_point now) {
        DriverRestarts due;
        due.hid = wanted.hid != running_.hid;
        due.midi = midi_settle_.Due(wanted.midi, running_.midi, now);
        due.keys = keys_settle_.Due(wanted.keys, running_.keys, now);
        due.guitar = guitar_settle_.Due(wanted.guitar, running_.guitar, now);
        return Take(wanted, due);
    }

    // Play's last look: as Due, but a MIDI change restarts without waiting
    DriverRestarts DueNow(const InstrumentDriverSettings& wanted) {
        DriverRestarts due;
        due.hid = wanted.hid != running_.hid;
        due.midi = !(wanted.midi == running_.midi);
        due.keys = !(wanted.keys == running_.keys);
        due.guitar = !(wanted.guitar == running_.guitar);
        return Take(wanted, due);
    }

    // the settings the drivers run with now
    const InstrumentDriverSettings& running() const { return running_; }

private:
    // the drivers `due` restarts run `wanted` from now; a running drums driver
    // that isn't restarted is handed its live settings when they changed (a
    // restarted one reads them as it starts)
    DriverRestarts Take(const InstrumentDriverSettings& wanted, DriverRestarts due) {
        if (due.hid) running_.hid = wanted.hid;
        if (due.midi) running_.midi = wanted.midi;
        if (due.keys) running_.keys = wanted.keys;
        if (due.guitar) running_.guitar = wanted.guitar;
        due.live = !due.midi && !(wanted.live == running_.live);
        running_.live = wanted.live;
        return due;
    }

    InstrumentDriverSettings running_;
    RestartDebounce<MidiConfig> midi_settle_{kMidiSettle};
    RestartDebounce<MidiKeysConfig> keys_settle_{kMidiSettle};
    RestartDebounce<MidiGuitarConfig> guitar_settle_{kMidiSettle};
};

}
