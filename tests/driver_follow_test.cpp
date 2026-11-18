// Checks which of band3's instrument drivers restart for the launcher's
// settings (src/Input/driver_follow.h), as v0.10's input_system did: the HID
// driver at once, a MIDI driver once its settings have settled, the MIDI drums'
// live settings handed to the running driver without a restart.

#include <doctest/doctest.h>
#include <chrono>
#include "src/Input/driver_follow.h"

using namespace band3::input;
using namespace std::chrono_literals;

namespace {

const DriverFollower::Clock::time_point t0{};

InstrumentDriverSettings Off() { return {}; }

}

TEST_CASE("nothing restarts while the settings are the ones the drivers started with") {
    DriverFollower follow(Off());
    CHECK_FALSE(follow.Due(Off(), t0).any());
    CHECK_FALSE(follow.Due(Off(), t0 + 1s).any());
}

TEST_CASE("the HID driver restarts as soon as hid_instruments changes, once") {
    DriverFollower follow(Off());
    InstrumentDriverSettings wanted = Off();
    wanted.hid = true;
    const DriverRestarts due = follow.Due(wanted, t0);
    CHECK(due.hid);
    CHECK_FALSE(due.midi);
    CHECK_FALSE(due.keys);
    CHECK_FALSE(due.guitar);
    CHECK_FALSE(follow.Due(wanted, t0 + 16ms).any());
    CHECK(follow.running().hid);
}

TEST_CASE("a MIDI driver restarts once its settings have settled") {
    DriverFollower follow(Off());
    InstrumentDriverSettings wanted = Off();
    wanted.midi.enabled = true;
    wanted.midi.device = "loop";
    CHECK_FALSE(follow.Due(wanted, t0).midi);
    // a port typed a letter at a time
    wanted.midi.device = "loopMIDI";
    CHECK_FALSE(follow.Due(wanted, t0 + 100ms).midi);
    CHECK_FALSE(follow.Due(wanted, t0 + 399ms).midi);
    CHECK(follow.Due(wanted, t0 + 400ms).midi);
    CHECK_FALSE(follow.Due(wanted, t0 + 416ms).any());
    CHECK(follow.running().midi.device == "loopMIDI");
}

TEST_CASE("the keyboard and the guitar restart for their own settings alone") {
    DriverFollower follow(Off());
    InstrumentDriverSettings wanted = Off();
    wanted.keys.enabled = true;
    wanted.guitar.pedal_device = "pedal";
    follow.Due(wanted, t0);
    const DriverRestarts due = follow.Due(wanted, t0 + 300ms);
    CHECK(due.keys);
    CHECK(due.guitar);
    CHECK_FALSE(due.midi);
    CHECK_FALSE(due.hid);
}

TEST_CASE("the MIDI drums' live settings reach the running driver without a restart") {
    InstrumentDriverSettings started = Off();
    started.midi.enabled = true;
    DriverFollower follow(started);
    InstrumentDriverSettings wanted = started;
    wanted.live.min_velocity = 40;
    DriverRestarts due = follow.Due(wanted, t0);
    CHECK(due.live);
    CHECK_FALSE(due.midi);
    CHECK_FALSE(follow.Due(wanted, t0 + 16ms).live);
    CHECK(follow.running().live.min_velocity == 40);
}

TEST_CASE("Play's last look restarts what hasn't settled yet") {
    DriverFollower follow(Off());
    InstrumentDriverSettings wanted = Off();
    wanted.midi.enabled = true;
    CHECK_FALSE(follow.Due(wanted, t0).midi);
    CHECK(follow.DueNow(wanted).midi);
    CHECK_FALSE(follow.Due(wanted, t0 + 1s).any());
}
