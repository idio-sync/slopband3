#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <rex/input/input_driver.h>
#include "midi_guitar.h"

// A guitar with a hexaphonic MIDI pickup (see midi_guitar.h), read with RtMidi
// and reported to RB3 as a 22-fret Squier Pro Guitar on its own player slot.
// Experimental. Turned on by the midi_guitar setting; midi_guitar_device picks
// the MIDI input port, and midi_guitar_overdrive_device, if set, a second port
// for the overdrive pedal alone (only its controller messages are read). The
// channels, tuning, pedal controller and invert_pedal are read as it plays.

namespace band3::input {

std::unique_ptr<rex::input::InputDriver> CreateMidiGuitarDriver();

// the MIDI guitar driver's guitar
bool IsMidiGuitar(const rex::input::DeviceInfo& device);

// For the Instrument Lab and the launcher.
struct MidiGuitarStatus {
    bool running = false;
    // the port being played, empty while none is open ("harness" for the test
    // harness's guitar, midi_guitar_test_device)
    std::string port;
    // the pedal's own port, empty while none is open or none is set
    std::string pedal_port;
    // every MIDI input port
    std::vector<std::string> ports;
    // what the most recent messages did, newest last, up to 12
    std::vector<midi_guitar::Event> recent;
    midi_guitar::Mode mode = midi_guitar::Mode::kMenus;
    midi_guitar::Settings settings;
    // each string as the game last read it, low E first
    std::array<uint8_t, kStringCount> frets{};
    std::array<uint8_t, kStringCount> velocities{};
    bool pedal = false;
    // midi_guitar_channels or midi_guitar_tuning doesn't parse, so its default
    // stands
    bool bad_channels = false;
    bool bad_tuning = false;
};

MidiGuitarStatus GetMidiGuitarStatus();

// The test harness's `midi_guitar` command: hands the running driver a message
// as its port would. False when no driver runs. With midi_guitar_test_device
// (and the harness on), the first message connects the harness's guitar if no
// port is open, so a script can free a player for it first.
bool InjectMidiGuitarMessage(std::span<const uint8_t> message);

}
