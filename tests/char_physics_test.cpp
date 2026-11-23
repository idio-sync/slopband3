// Checks src/Hooks/char_physics.h: hair and cloth step at the console's 30 a
// second whatever the frame cap and background_fps, the drawn pose moves
// evenly between steps, and the per-poll filters blend as the console's 30
// polls a second did.

#include <doctest/doctest.h>
#include <cmath>
#include <vector>
#include "src/Hooks/char_physics.h"

using namespace band3::char_physics;

namespace {

struct Poll {
    int frame;
    StepPlan plan;
    bool drawn;
};

// The game's polls of a venue character over `seconds`: at `hz`, the world
// drawn every `period` frames (ProcCounter: frame f draws the world when
// f % period == 0; the world isn't polled on the frame after a world-only
// one, so polls fall on f % period != 1, and the one on f % period == 0 is
// the one drawn). period <= 1: polled and drawn every frame.
std::vector<Poll> RunVenue(double hz, int period, double seconds, int first_frame = 0,
                           double step_rate = 30) {
    std::vector<Poll> polls;
    StepClock clock;
    const double T = 1.0 / step_rate;
    const double drawn_every = (period > 1 ? period : 1) / hz;
    int last = -1;
    const int frames = static_cast<int>(seconds * hz);
    for (int f = first_frame; f < first_frame + frames; f++) {
        if (period > 1 && f % period == 1) continue;
        const bool drawn = period <= 1 || f % period == 0;
        const double dt = last < 0 ? 0 : (f - last) / hz;
        last = f;
        polls.push_back({f, Advance(clock, dt, T, drawn_every, drawn), drawn});
    }
    return polls;
}

int TotalSteps(const std::vector<Poll>& polls) {
    int n = 0;
    for (const Poll& p : polls) n += p.plan.steps;
    return n;
}

// the drawn pose's place on the steps' timeline: steps so far less one, plus alpha
std::vector<double> DrawnPlaces(const std::vector<Poll>& polls) {
    std::vector<double> out;
    int steps = 0;
    for (const Poll& p : polls) {
        steps += p.plan.steps;
        if (p.drawn) out.push_back(steps - 1 + p.plan.alpha);
    }
    return out;
}

}  // namespace

TEST_CASE("the console's own schedule: one step a poll, drawn as stepped") {
    const auto polls = RunVenue(60, 2, 10);
    for (const Poll& p : polls) {
        CHECK(p.plan.steps == 1);
        CHECK(p.plan.alpha == 1);
    }
    CHECK(TotalSteps(polls) == 300);
}

TEST_CASE("30 steps a second at every frame cap and background rate") {
    struct Case {
        double hz;
        int period;
    } cases[] = {{60, 2}, {60, 1}, {120, 4}, {120, 2}, {120, 1}, {144, 5}, {144, 1},
                 {240, 8}, {240, 4}, {240, 1}, {180, 6}, {165, 6}};
    for (const Case& c : cases) {
        for (int phase = 0; phase < 3; phase++) {
            CAPTURE(c.hz);
            CAPTURE(c.period);
            CAPTURE(phase);
            const auto polls = RunVenue(c.hz, c.period, 20, phase);
            CHECK(std::abs(TotalSteps(polls) - 600) <= 2);
            for (const Poll& p : polls) CHECK(p.plan.steps <= 2);
        }
    }
}

TEST_CASE("with the venue at its own rate the drawn pose is the last step's") {
    for (int phase = 0; phase < 8; phase++) {
        CAPTURE(phase);
        for (auto [hz, period] : {std::pair{120.0, 4}, {240.0, 8}, {144.0, 5}}) {
            const auto polls = RunVenue(hz, period, 5, phase);
            for (size_t i = 3; i < polls.size(); i++)
                if (polls[i].drawn) CHECK(polls[i].plan.alpha == 1);
        }
    }
}

TEST_CASE("drawn faster than it steps, each drawn frame moves the same share of a step") {
    struct Case {
        double hz;
        int period;
        double share;
    } cases[] = {{240, 1, 1.0 / 8}, {240, 4, 0.5}, {120, 1, 0.25}, {120, 2, 0.5},
                 {60, 1, 0.5}, {240, 2, 0.25}};
    for (const Case& c : cases) {
        for (int phase = 0; phase < 8; phase++) {
            CAPTURE(c.hz);
            CAPTURE(c.period);
            CAPTURE(phase);
            const auto places = DrawnPlaces(RunVenue(c.hz, c.period, 4, phase));
            // after the clock lines up (its first few drawn frames)
            for (size_t i = 12; i < places.size(); i++)
                CHECK(places[i] - places[i - 1] == doctest::Approx(c.share).epsilon(1e-6));
        }
    }
}

TEST_CASE("a hitch steps three at most and drops the rest") {
    StepClock clock;
    Advance(clock, 0, 1.0 / 30, 1.0 / 60, true);
    StepPlan plan = Advance(clock, 1.0, 1.0 / 30, 1.0 / 60, true);
    CHECK(plan.steps == kMaxStepsPerPoll);
    CHECK(clock.acc < 1.0 / 30);
    plan = Advance(clock, 1.0 / 60, 1.0 / 30, 1.0 / 60, true);
    CHECK(plan.steps <= 1);
}

TEST_CASE("paused time (dt 0) neither steps nor moves the drawn pose") {
    StepClock clock;
    Advance(clock, 0, 1.0 / 30, 1.0 / 240, true);
    Advance(clock, 3.0 / 240, 1.0 / 30, 1.0 / 240, true);
    const StepPlan before = Advance(clock, 0, 1.0 / 30, 1.0 / 240, true);
    for (int i = 0; i < 100; i++) {
        const StepPlan p = Advance(clock, 0, 1.0 / 30, 1.0 / 240, true);
        CHECK(p.steps == 0);
        CHECK(p.alpha == before.alpha);
    }
}

TEST_CASE("the first poll steps once, as the game does") {
    StepClock clock;
    const StepPlan p = Advance(clock, 5, 1.0 / 30, 1.0 / 240, true);
    CHECK(p.steps == 1);
    CHECK(p.alpha == 1);
}

TEST_CASE("the console's rates") {
    CHECK(ConsoleStepRate(true) == 30);
    CHECK(ConsoleStepRate(false) == 60);
    CHECK(ConsolePollRate(true, true) == 30);
    CHECK(ConsolePollRate(true, false) == 60);
    CHECK(ConsolePollRate(false, true) == 60);
}

TEST_CASE("a per-poll filter blends as the console's polls did") {
    // one console poll's time: the game's own share
    CHECK(TimeBasedShare(0.1, 1.0 / 30, 30) == doctest::Approx(0.1));
    CHECK(TimeBasedShare(0.5, 1.0 / 30, 30) == doctest::Approx(0.5));
    // eight polls at 240 Hz blend as much as one at 30
    const double s = TimeBasedShare(0.1, 1.0 / 240, 30);
    CHECK(1 - std::pow(1 - s, 8) == doctest::Approx(0.1));
    const double h = TimeBasedShare(0.5, 1.0 / 240, 30);
    CHECK(1 - std::pow(1 - h, 8) == doctest::Approx(0.5));
    // no time, no blend; not known, one poll's
    CHECK(TimeBasedShare(0.1, 0, 30) == 0);
    CHECK(TimeBasedShare(0.1, -1, 30) == doctest::Approx(0.1));
    // menus at 60 polls a second polled every 60 Hz frame
    CHECK(TimeBasedShare(0.1, 1.0 / 60, 60) == doctest::Approx(0.1));
}

TEST_CASE("frames: to a parent's frame and back") {
    Xfm parent;
    const double c = std::cos(0.7), s = std::sin(0.7);
    parent.m[0] = {c * 2, s * 2, 0};  // scaled
    parent.m[1] = {-s, c, 0};
    parent.m[2] = {0, 0.3, 1.5};  // sheared
    parent.v = {10, -4, 3};
    const Vec3 p{1.5, -2, 7};
    const Vec3 back = FromLocal(parent, ToLocal(parent, p));
    CHECK(back.x == doctest::Approx(p.x));
    CHECK(back.y == doctest::Approx(p.y));
    CHECK(back.z == doctest::Approx(p.z));
    const Vec3 d = DirFromLocal(parent, DirToLocal(parent, Vec3{0, 1, 0}));
    CHECK(d.y == doctest::Approx(1));
    CHECK(d.x == doctest::Approx(0).epsilon(1e-9));

    Xfm world;
    world.m[0] = {0, 1, 0};
    world.m[1] = {-1, 0, 0};
    world.m[2] = {0, 0, 1};
    world.v = {3, 3, 3};
    const Xfm again = XfmFromLocal(parent, XfmToLocal(parent, world));
    for (int i = 0; i < 3; i++) {
        CHECK(again.m[i].x == doctest::Approx(world.m[i].x).epsilon(1e-9));
        CHECK(again.m[i].y == doctest::Approx(world.m[i].y).epsilon(1e-9));
        CHECK(again.m[i].z == doctest::Approx(world.m[i].z).epsilon(1e-9));
    }
    CHECK(again.v.x == doctest::Approx(3));
}

TEST_CASE("frames: the pose between two steps keeps its axes square") {
    Xfm a, b;
    b.m[0] = {0, 1, 0};
    b.m[1] = {-1, 0, 0};
    b.v = {0, 0, 2};
    const Xfm at0 = LerpXfm(a, b, 0), at1 = LerpXfm(a, b, 1), mid = LerpXfm(a, b, 0.5);
    CHECK(at0.m[0].x == doctest::Approx(1));
    CHECK(at1.m[0].y == doctest::Approx(1));
    CHECK(mid.v.z == doctest::Approx(1));
    CHECK(Dot(mid.m[0], mid.m[1]) == doctest::Approx(0).epsilon(1e-9));
    CHECK(Dot(mid.m[1], mid.m[2]) == doctest::Approx(0).epsilon(1e-9));
    CHECK(Dot(mid.m[0], mid.m[0]) == doctest::Approx(1));
}
