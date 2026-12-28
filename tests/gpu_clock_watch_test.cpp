// Checks src/gpu_clock_watch.h: pp_od_clk_voltage's OD_SCLK lines are read as
// the Steam Deck's kernel writes them, and the detector warns about a busy GPU
// held below its manual lowest clock (2026-12-05's 200 MHz under a 1600 MHz
// lock) but not about an idle one, a low clock that was asked for, automatic
// mode or a moment's dip, and says when the clock is back.

#include <doctest/doctest.h>
#include "src/gpu_clock_watch.h"

using namespace band3::gpu_clock_watch;

namespace {

// the Deck's (Van Gogh's) pp_od_clk_voltage, the slider at 1600
constexpr const char* kDeckOd =
    "OD_SCLK:\n"
    "0:       1600Mhz\n"
    "1:       1600Mhz\n"
    "OD_RANGE:\n"
    "SCLK:     200Mhz       1600Mhz\n"
    "CCLK:    1400Mhz       3500Mhz\n"
    "CCLK_RANGE in Core0:\n"
    "0:       1400Mhz\n"
    "1:       3500Mhz\n";

Sample Stuck() { return {.manual = true, .min_mhz = 1600, .mhz = 200, .busy = 100}; }
Sample Fine() { return {.manual = true, .min_mhz = 1600, .mhz = 1600, .busy = 100}; }

int CountEvents(Detector& d, const Sample& s, int n, Detector::Event want) {
    int seen = 0;
    for (int i = 0; i < n; i++)
        if (d.Add(s) == want) seen++;
    return seen;
}

}  // namespace

TEST_CASE("gpu_clock_watch: OD_SCLK's lowest and highest clock") {
    const auto range = ParseOdSclk(kDeckOd);
    REQUIRE(range);
    CHECK(range->first == 1600);
    CHECK(range->second == 1600);

    const auto auto_mode = ParseOdSclk("OD_SCLK:\n0:        200Mhz\n1:       1600Mhz\nOD_RANGE:\n");
    REQUIRE(auto_mode);
    CHECK(auto_mode->first == 200);
    CHECK(auto_mode->second == 1600);

    CHECK_FALSE(ParseOdSclk(""));
    CHECK_FALSE(ParseOdSclk("OD_SCLK:\n"));
    CHECK_FALSE(ParseOdSclk("OD_SCLK:\n0: 1600Mhz\n"));
    CHECK_FALSE(ParseOdSclk("OD_SCLK:\n1: 1600Mhz\n0: 200Mhz\n"));
    CHECK_FALSE(ParseOdSclk("OD_SCLK:\n0: fast\n1: 1600Mhz\n"));
}

TEST_CASE("gpu_clock_watch: a busy GPU under its lock warns once, after 20 samples") {
    Detector d;
    for (int i = 0; i < 19; i++) CHECK(d.Add(Stuck()) == Detector::Event::kNone);
    CHECK(d.Add(Stuck()) == Detector::Event::kStuck);
    CHECK(d.Stuck());
    CHECK(d.StuckMin() == 1600);
    // staying stuck doesn't warn again
    CHECK(CountEvents(d, Stuck(), 400, Detector::Event::kStuck) == 0);
}

TEST_CASE("gpu_clock_watch: idle samples neither count nor clear") {
    Detector d;
    Sample idle = Stuck();
    idle.busy = 5;
    for (int i = 0; i < 10; i++) d.Add(Stuck());
    CHECK(CountEvents(d, idle, 100, Detector::Event::kStuck) == 0);
    for (int i = 0; i < 9; i++) CHECK(d.Add(Stuck()) == Detector::Event::kNone);
    CHECK(d.Add(Stuck()) == Detector::Event::kStuck);
}

TEST_CASE("gpu_clock_watch: a clock that was asked for, or no lock, says nothing") {
    Detector d;
    // the slider at its bottom
    CHECK(CountEvents(d, {.manual = true, .min_mhz = 200, .mhz = 200, .busy = 100}, 100,
                      Detector::Event::kStuck) == 0);
    // automatic: the governor picks, even 200 while busy
    CHECK(CountEvents(d, {.manual = false, .min_mhz = -1, .mhz = 200, .busy = 100}, 100,
                      Detector::Event::kStuck) == 0);
    // manual but the lowest clock unread
    CHECK(CountEvents(d, {.manual = true, .min_mhz = -1, .mhz = 200, .busy = 100}, 100,
                      Detector::Event::kStuck) == 0);
    // a slider at 800 and the GPU at 790
    CHECK(CountEvents(d, {.manual = true, .min_mhz = 800, .mhz = 790, .busy = 100}, 100,
                      Detector::Event::kStuck) == 0);
}

TEST_CASE("gpu_clock_watch: a dip that recovers is no warning") {
    Detector d;
    for (int round = 0; round < 50; round++) {
        for (int i = 0; i < 15; i++) CHECK(d.Add(Stuck()) == Detector::Event::kNone);
        CHECK(d.Add(Fine()) == Detector::Event::kNone);
    }
    CHECK_FALSE(d.Stuck());
}

TEST_CASE("gpu_clock_watch: back after 8 good samples, and warns again if stuck again") {
    Detector d;
    CHECK(CountEvents(d, Stuck(), 20, Detector::Event::kStuck) == 1);
    for (int i = 0; i < 7; i++) CHECK(d.Add(Fine()) == Detector::Event::kNone);
    // a stuck sample starts the count over
    CHECK(d.Add(Stuck()) == Detector::Event::kNone);
    for (int i = 0; i < 7; i++) CHECK(d.Add(Fine()) == Detector::Event::kNone);
    CHECK(d.Add(Fine()) == Detector::Event::kBack);
    CHECK_FALSE(d.Stuck());
    CHECK(CountEvents(d, Stuck(), 20, Detector::Event::kStuck) == 1);
}

TEST_CASE("gpu_clock_watch: turning the lock off counts as back") {
    Detector d;
    CHECK(CountEvents(d, Stuck(), 20, Detector::Event::kStuck) == 1);
    const Sample off{.manual = false, .min_mhz = -1, .mhz = 200, .busy = 100};
    CHECK(CountEvents(d, off, 8, Detector::Event::kBack) == 1);
}

namespace {

using Action = ClockKeeper::Action;

const Sample kAuto{.manual = false, .min_mhz = -1, .mhz = 750, .busy = 60};
Sample Locked(int mhz) { return {.manual = true, .min_mhz = mhz, .mhz = double(mhz), .busy = 60}; }

}  // namespace

TEST_CASE("gpu_clock: off, it never touches the GPU") {
    ClockKeeper k;
    for (int i = 0; i < 100; i++) CHECK(k.Look(0, i % 2 ? kAuto : Locked(1600)) == Action::kNone);
}

TEST_CASE("gpu_clock: asks for the clock, sees it took, and puts it back when turned off") {
    ClockKeeper k;
    CHECK(k.Look(1600, kAuto) == Action::kApply);
    CHECK(k.Look(1600, Locked(1600)) == Action::kHeld);
    for (int i = 0; i < 100; i++) CHECK(k.Look(1600, Locked(1600)) == Action::kNone);
    CHECK(k.Look(0, Locked(1600)) == Action::kRestore);
    CHECK(k.Look(0, kAuto) == Action::kNone);
}

TEST_CASE("gpu_clock: Steam's slider at the same clock is left alone, and not put back") {
    ClockKeeper k;
    CHECK(k.Look(1600, Locked(1600)) == Action::kHeld);
    CHECK(k.Look(0, Locked(1600)) == Action::kNone);
}

TEST_CASE("gpu_clock: a clock Steam changes mid-game is asked for again") {
    ClockKeeper k;
    k.Look(1600, kAuto);
    k.Look(1600, Locked(1600));
    SUBCASE("back to automatic") { CHECK(k.Look(1600, kAuto) == Action::kApply); }
    SUBCASE("another clock") { CHECK(k.Look(1600, Locked(200)) == Action::kApply); }
    CHECK(k.Look(1600, Locked(1600)) == Action::kHeld);
}

TEST_CASE("gpu_clock: a clock that never takes warns once, and is tried again now and then") {
    ClockKeeper k;
    for (int i = 0; i < ClockKeeper::kTries; i++) CHECK(k.Look(1600, kAuto) == Action::kApply);
    CHECK(k.Look(1600, kAuto) == Action::kFailed);
    int applied = 0;
    for (int i = 0; i < 10 * ClockKeeper::kRetryLooks; i++) {
        const Action a = k.Look(1600, kAuto);
        CHECK(a != Action::kFailed);
        if (a == Action::kApply) applied++;
    }
    CHECK(applied >= 8);
    CHECK(applied <= 10);
    // it takes after all, then fails again: worth another warning
    CHECK(k.Look(1600, Locked(1600)) == Action::kHeld);
    for (int i = 0; i < ClockKeeper::kTries; i++) CHECK(k.Look(1600, kAuto) == Action::kApply);
    CHECK(k.Look(1600, kAuto) == Action::kFailed);
}

TEST_CASE("gpu_clock: a new value is asked for at once") {
    ClockKeeper k;
    for (int i = 0; i <= ClockKeeper::kTries; i++) k.Look(1600, kAuto);
    CHECK(k.Look(1200, kAuto) == Action::kApply);
    CHECK(k.Look(1200, Locked(1200)) == Action::kHeld);
    CHECK(k.Look(1400, Locked(1200)) == Action::kApply);
}
