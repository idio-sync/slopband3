// Checks src/Hooks/frame_steps.h: whatever the frame rate, a second is 60 of
// the console's frames, and a filter gets as far in it.

#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include "src/Hooks/frame_steps.h"

using band3::frame_steps::Clock;
using band3::frame_steps::ShareFor;

TEST_CASE("a second is 60 steps at any frame rate") {
    for (double fps : {24.0, 30.0, 60.0, 75.0, 120.0, 144.0, 165.0, 240.0}) {
        CAPTURE(fps);
        Clock clock;
        double frames = 0;
        int ticks = 0;
        for (int i = 0; i < int(fps) * 10; i++) {
            clock.Advance(1 / fps);
            frames += clock.Frames();
            ticks += clock.Ticks();
        }
        CHECK(frames == doctest::Approx(600));
        CHECK(std::abs(ticks - 600) <= 1);
    }
}

TEST_CASE("each frame at 60 fps is one step, though they come unevenly") {
    Clock clock;
    for (int i = 0; i < 600; i++) {
        // up to 3 ms late, made up for by the next
        clock.Advance(1 / 60.0 + (i % 2 ? -0.003 : 0.003));
        CHECK(clock.Ticks() == 1);
    }
}

TEST_CASE("at 240 fps every fourth frame is a step") {
    Clock clock;
    int since = 0, steps = 0;
    for (int i = 0; i < 240; i++) {
        clock.Advance(1 / 240.0);
        CHECK(clock.Ticks() <= 1);
        since++;
        if (!clock.Ticks()) continue;
        if (steps++) CHECK(since == 4);
        since = 0;
    }
}

TEST_CASE("a stall is a few steps, not all it lasted") {
    Clock clock;
    clock.Advance(10);
    CHECK(clock.Frames() == Clock::kMaxFrames);
    CHECK(clock.Ticks() == int(Clock::kMaxFrames));
    clock.Advance(1 / 60.0);
    CHECK(clock.Ticks() == 1);
}

TEST_CASE("a clock that goes back takes no step") {
    Clock clock;
    clock.Advance(-1);
    CHECK(clock.Frames() == 0);
    CHECK(clock.Ticks() == 0);
}

TEST_CASE("a filter goes as far in a 60 Hz frame however it's divided") {
    CHECK(ShareFor(0.25, 1) == doctest::Approx(0.25));
    double left = 1;
    for (int i = 0; i < 4; i++) left *= 1 - ShareFor(0.25, 0.25);
    CHECK(1 - left == doctest::Approx(0.25));
    CHECK(ShareFor(0.25, 0) == doctest::Approx(0));
    CHECK(ShareFor(1, 0.25) == doctest::Approx(1));
}
