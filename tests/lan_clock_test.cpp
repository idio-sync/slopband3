// Checks LAN Play's clock estimate and song-time follower (src/Net/lan_clock.cpp).

#include <doctest/doctest.h>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include "src/Net/lan_clock.h"

using namespace band3::lan;

namespace {

constexpr int64_t kOffset = 123456;  // host minus guest, µs

// One exchange at guest time `send`: `out_us` on the way to the host, `back_us` on
// the way back, the host taking 50 µs to answer.
ClockSample Exchange(int64_t send, int64_t out_us, int64_t back_us) {
    const int64_t t1 = send + kOffset + out_us;
    const int64_t t2 = t1 + 50;
    return {send, t1, t2, t2 - kOffset + back_us};
}

// Deterministic jitter in [0, 100) µs
int64_t Jitter(int i, int salt) { return (i * 37 + salt * 61) % 100; }

}  // namespace

TEST_CASE("lan clock: no estimate under 4 samples") {
    ClockEstimate estimate;
    for (int i = 0; i < 3; ++i) {
        CHECK_FALSE(estimate.OffsetUs().has_value());
        CHECK_FALSE(estimate.RoundTripUs().has_value());
        estimate.Add(Exchange(i * 100000, 1000, 1000));
    }
    CHECK_FALSE(estimate.OffsetUs().has_value());
    estimate.Add(Exchange(300000, 1000, 1000));
    REQUIRE(estimate.OffsetUs().has_value());
    CHECK(*estimate.OffsetUs() == kOffset);
    CHECK(*estimate.RoundTripUs() == 2000);
}

TEST_CASE("lan clock: symmetric 1 ms delays recover the offset") {
    ClockEstimate estimate;
    for (int i = 0; i < 40; ++i) {
        const int64_t delay = 1000 + Jitter(i, 0);
        estimate.Add(Exchange(i * 200000, delay, delay));
    }
    REQUIRE(estimate.OffsetUs().has_value());
    CHECK(std::llabs(*estimate.OffsetUs() - kOffset) <= 50);
    REQUIRE(estimate.RoundTripUs().has_value());
    CHECK(*estimate.RoundTripUs() >= 2000);
    CHECK(*estimate.RoundTripUs() < 2200);
}

TEST_CASE("lan clock: one slow leg on a fifth of the samples doesn't move it") {
    ClockEstimate estimate;
    for (int i = 0; i < 40; ++i) {
        int64_t out_us = 1000 + Jitter(i, 1), back_us = 1000 + Jitter(i, 2);
        // a 30 ms delay on one leg alone shifts that sample's offset by 15 ms
        if (i % 5 == 0) out_us += 30000;
        estimate.Add(Exchange(i * 200000, out_us, back_us));
    }
    REQUIRE(estimate.OffsetUs().has_value());
    CHECK(std::llabs(*estimate.OffsetUs() - kOffset) <= 200);
}

TEST_CASE("lan clock: only the last 32 samples count") {
    ClockEstimate estimate;
    // 32 old samples from before the host's clock moved 10 ms, all with shorter
    // round trips than the new ones, which would win were they still kept
    for (int i = 0; i < 32; ++i) {
        ClockSample s = Exchange(i * 1000, 500, 500);
        s.t1 += 10000;
        s.t2 += 10000;
        estimate.Add(s);
    }
    for (int i = 0; i < 32; ++i) estimate.Add(Exchange(100000 + i * 1000, 1000, 1000));
    REQUIRE(estimate.OffsetUs().has_value());
    CHECK(*estimate.OffsetUs() == kOffset);
}

TEST_CASE("lan clock: an impossible sample is ignored") {
    ClockEstimate estimate;
    // the reply arriving before the request left: a broken or forged packet
    for (int i = 0; i < 8; ++i) estimate.Add({i * 1000, 500, 400, i * 1000 - 5000});
    CHECK_FALSE(estimate.OffsetUs().has_value());
}

TEST_CASE("lan clock: a sample whose sums would overflow is ignored") {
    constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
    constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
    ClockEstimate estimate;
    for (int i = 0; i < 8; ++i) {
        // the host's times at either end of the clock: t1 - t0 and t2 - t3 overflow
        estimate.Add({i * 1000, kMax - 10, kMax - 5, i * 1000 + 2000});
        estimate.Add({i * 1000, kMin + 5, kMin + 10, i * 1000 + 2000});
        // the guest's wait itself overflowing
        estimate.Add({kMin + i, 0, 10, kMax - i});
        // a host taking longer than the clock can count
        estimate.Add({i * 1000, kMin, kMax, i * 1000 + 2000});
    }
    CHECK_FALSE(estimate.OffsetUs().has_value());
    CHECK_FALSE(estimate.RoundTripUs().has_value());
}

TEST_CASE("lan clock: a round trip over a second is ignored") {
    ClockEstimate estimate;
    for (int i = 0; i < 8; ++i) estimate.Add(Exchange(i * 3000000, 600000, 500000));
    CHECK_FALSE(estimate.OffsetUs().has_value());
    // exactly a second still counts
    for (int i = 0; i < 4; ++i) estimate.Add(Exchange(30000000 + i * 3000000, 500000, 500000));
    REQUIRE(estimate.OffsetUs().has_value());
    CHECK(*estimate.OffsetUs() == kOffset);
}

namespace {

// The host's song time as it would send it, at host clock time host_us
HostSongTime Host(int64_t host_us, double song_ms, bool playing = true, double lag_ms = 0) {
    return {host_us, song_ms, playing, lag_ms};
}

}  // namespace

TEST_CASE("lan follower: a start skew jumps once, then holds") {
    Follower follower;
    // the guest's song starts 40 ms ahead of the host's
    double correction = 0;
    for (int i = 0; i < 600; ++i) {
        const int64_t guest_us = 5000000 + i * 16667;
        const double song_ms = i * 16.667;
        const HostSongTime host = Host(guest_us + kOffset, song_ms);
        correction = follower.Update(guest_us, song_ms + 40.0, true, host, kOffset, 0);
        CHECK(std::abs(follower.ErrorMs()) <= 1.0);
    }
    CHECK(correction == doctest::Approx(-40.0).epsilon(0.001));
    CHECK(follower.Jumps() == 1);
    CHECK(follower.WorstErrorMs() <= 1.0);
}

TEST_CASE("lan follower: the target takes in both audio lags and the host's extrapolation") {
    Follower follower;
    // the host's sample is 30 ms old: its song has moved on 30 ms since
    const int64_t guest_us = 1000000;
    const HostSongTime host = Host(guest_us + kOffset - 30000, 2000.0, true, 20.0);
    // target = 2000 + 30 - 20 (host's lag) + 35 (own lag) = 2045
    const double correction = follower.Update(guest_us, 2000.0, true, host, kOffset, 35.0);
    CHECK(correction == doctest::Approx(45.0));
    CHECK(follower.ErrorMs() == doctest::Approx(0.0));
}

TEST_CASE("lan follower: 100 ppm of drift over a 300 s song never jumps again") {
    Follower follower;
    for (int i = 0; i <= 18000; ++i) {
        const int64_t guest_us = i * 16667LL;
        const double host_ms = guest_us / 1000.0;
        // the guest's song clock runs 100 ppm fast: 30 ms ahead by the end
        const double guest_ms = host_ms * 1.0001;
        follower.Update(guest_us, guest_ms, true, Host(guest_us + kOffset, host_ms), kOffset, 0);
        CHECK(std::abs(follower.ErrorMs()) <= 5.0);
    }
    CHECK(follower.Jumps() == 1);
    CHECK(follower.WorstErrorMs() <= 5.0);
}

TEST_CASE("lan follower: a 2 s pause on both sides isn't drift") {
    Follower follower;
    int64_t guest_us = 0;
    double song_ms = 0;
    auto step = [&](bool playing) {
        guest_us += 16667;
        if (playing) song_ms += 16.667;
        follower.Update(guest_us, song_ms + 3.0, playing,
                        Host(guest_us + kOffset, song_ms, playing), kOffset, 0);
    };
    for (int i = 0; i < 300; ++i) step(true);
    const double before = follower.Update(guest_us, song_ms + 3.0, true,
                                          Host(guest_us + kOffset, song_ms), kOffset, 0);
    for (int i = 0; i < 120; ++i) step(false);  // 2 s paused
    for (int i = 0; i < 300; ++i) {
        step(true);
        CHECK(std::abs(follower.ErrorMs()) < 1.0);
    }
    CHECK(follower.Jumps() == 1);
    CHECK(follower.Update(guest_us, song_ms + 3.0, true, Host(guest_us + kOffset, song_ms),
                          kOffset, 0) == doctest::Approx(before));
}

TEST_CASE("lan follower: a host that isn't playing holds the correction") {
    Follower follower;
    const HostSongTime host = Host(kOffset + 1000000, 1000.0);
    const double correction = follower.Update(1000000, 990.0, true, host, kOffset, 0);
    CHECK(correction == doctest::Approx(10.0));
    // the caller keeps passing the last sample, now marked not playing, for 3 s
    // while the guest's song runs on
    HostSongTime stale = host;
    stale.playing = false;
    for (int i = 1; i <= 180; ++i) {
        CHECK(follower.Update(1000000 + i * 16667, 990.0 + i * 16.667, true, stale, kOffset, 0) ==
              doctest::Approx(10.0));
    }
    CHECK(follower.Jumps() == 1);
}

TEST_CASE("lan follower: nothing happens until both play") {
    Follower follower;
    CHECK(follower.Update(0, 0, false, Host(kOffset, 0, true), kOffset, 0) == 0.0);
    CHECK(follower.Update(16667, 0, true, Host(kOffset + 16667, 500, false), kOffset, 0) == 0.0);
    CHECK(follower.Jumps() == 0);
}

TEST_CASE("lan follower: small errors slew at 2 ms a second; over 50 ms jumps") {
    Follower follower;
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    REQUIRE(follower.Jumps() == 1);
    // the guest stalls 10 ms, then 100 ms later is checked: 0.2 ms of slew allowed
    double correction = follower.Update(100000, 90.0, true, Host(kOffset + 100000, 100.0),
                                        kOffset, 0);
    CHECK(correction == doctest::Approx(0.2));
    CHECK(follower.ErrorMs() == doctest::Approx(-9.8));
    CHECK(follower.Jumps() == 1);
    // then a 60 ms stall: too far to trim
    correction = follower.Update(200000, 130.0, true, Host(kOffset + 200000, 200.0), kOffset, 0);
    CHECK(correction == doctest::Approx(70.0));
    CHECK(follower.ErrorMs() == doctest::Approx(0.0));
    CHECK(follower.Jumps() == 2);
    // the worst is how far off the guest ran, before the jump put it right
    CHECK(follower.WorstErrorMs() == doctest::Approx(69.8));
}

TEST_CASE("lan follower: Reset starts a new song") {
    Follower follower;
    follower.Update(0, 40.0, true, Host(kOffset, 0), kOffset, 0);
    follower.Update(100000, 150.0, true, Host(kOffset + 100000, 100.0), kOffset, 0);
    REQUIRE(follower.Jumps() == 1);
    REQUIRE(follower.WorstErrorMs() > 0);
    follower.Reset();
    CHECK(follower.Jumps() == 0);
    CHECK(follower.ErrorMs() == 0.0);
    CHECK(follower.WorstErrorMs() == 0.0);
    // the new song's first update jumps again, from no correction
    CHECK(follower.Update(200000, 5.0, true, Host(kOffset + 200000, 0), kOffset, 0) ==
          doctest::Approx(-5.0));
    CHECK(follower.Jumps() == 1);
}

TEST_CASE("lan follower: a LAN guest's 1% slew works off a 10 ms step in a second") {
    Follower follower(0.01);
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    REQUIRE(follower.Jumps() == 1);
    // a 10 ms step (two lost audio blocks), checked 100 ms later: 1 ms of slew
    double correction = follower.Update(100000, 90.0, true, Host(kOffset + 100000, 100.0),
                                        kOffset, 0);
    CHECK(correction == doctest::Approx(1.0));
    CHECK(follower.ErrorMs() == doctest::Approx(-9.0));
    // 900 ms on, the rest is worked off, without another jump
    correction = follower.Update(1000000, 990.0, true, Host(kOffset + 1000000, 1000.0), kOffset, 0);
    CHECK(correction == doctest::Approx(10.0));
    CHECK(follower.ErrorMs() == doctest::Approx(0.0));
    CHECK(follower.Jumps() == 1);
}

TEST_CASE("lan follower: Reset keeps the slew it was made with") {
    Follower follower(0.01);
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    follower.Reset();
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    CHECK(follower.Update(100000, 90.0, true, Host(kOffset + 100000, 100.0), kOffset, 0) ==
          doctest::Approx(1.0));
}

TEST_CASE("lan follower: a 60 ms error over 100 ms is slewed, not jumped, with a 150 ms hold") {
    Follower follower(0.01, 150.0);
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    REQUIRE(follower.Jumps() == 1);
    // the guest's song time 60 ms behind from 10 ms to 110 ms (guest time), then
    // back where it was
    double correction = 0;
    for (int64_t t = 10000; t <= 110000; t += 10000) {
        correction = follower.Update(t, t / 1000.0 - 60.0, true, Host(kOffset + t, t / 1000.0),
                                     kOffset, 0);
        CHECK(follower.Jumps() == 1);
    }
    // 1% of the 110 ms passed, worked on the error meanwhile
    CHECK(correction == doctest::Approx(1.1));
    follower.Update(120000, 120.0, true, Host(kOffset + 120000, 120.0), kOffset, 0);
    CHECK(follower.Jumps() == 1);
    CHECK(follower.ErrorMs() == doctest::Approx(1.1 - 0.1));
}

TEST_CASE("lan follower: a 60 ms error that lasts 160 ms jumps once, after the hold") {
    Follower follower(0.01, 150.0);
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    // the guest's song time 60 ms behind from 10 ms on, for good
    for (int64_t t = 10000; t <= 1000000; t += 10000) {
        follower.Update(t, t / 1000.0 - 60.0, true, Host(kOffset + t, t / 1000.0), kOffset, 0);
        // over 50 ms since 10 ms: held through 150 ms of it, jumped at 160 ms
        CHECK(follower.Jumps() == (t < 160000 ? 1 : 2));
        if (t >= 160000) CHECK(std::abs(follower.ErrorMs()) <= 1.0);
    }
    CHECK(follower.Jumps() == 2);
}

TEST_CASE("lan follower: the first followed update jumps at once, hold or not") {
    Follower follower(0.01, 150.0);
    // the guest's song starts 300 ms behind the host's
    CHECK(follower.Update(1000000, 700.0, true, Host(kOffset + 1000000, 1000.0), kOffset, 0) ==
          doctest::Approx(300.0));
    CHECK(follower.Jumps() == 1);
    CHECK(follower.ErrorMs() == doctest::Approx(0.0));
    // and again after a Reset, which keeps the hold
    follower.Reset();
    CHECK(follower.Update(2000000, 1900.0, true, Host(kOffset + 2000000, 2000.0), kOffset, 0) ==
          doctest::Approx(100.0));
    CHECK(follower.Jumps() == 1);
    // the hold is still there: a 60 ms step waits it out
    follower.Update(2010000, 1850.0, true, Host(kOffset + 2010000, 2010.0), kOffset, 0);
    CHECK(follower.Jumps() == 1);
}

TEST_CASE("lan follower: a first jump over the limit isn't made, for the rest of the song") {
    Follower follower(0.01, 150.0, 2000.0);
    CHECK_FALSE(follower.RefusedMs().has_value());
    // the host's song 5 s ahead of the guest's: another song, or one restarted
    CHECK(follower.Update(1000000, 1000.0, true, Host(kOffset + 1000000, 6000.0), kOffset, 0) ==
          0.0);
    CHECK(follower.Jumps() == 0);
    REQUIRE(follower.RefusedMs().has_value());
    CHECK(*follower.RefusedMs() == doctest::Approx(5000.0));
    // then near the host's: still not followed, until the next song
    CHECK(follower.Update(1100000, 6100.0, true, Host(kOffset + 1100000, 6110.0), kOffset, 0) ==
          0.0);
    CHECK(follower.Jumps() == 0);
    follower.Reset();
    CHECK_FALSE(follower.RefusedMs().has_value());
    CHECK(follower.Update(2000000, 1000.0, true, Host(kOffset + 2000000, 2999.0), kOffset, 0) ==
          doctest::Approx(1999.0));
    CHECK(follower.Jumps() == 1);
    // the limit is the first jump's alone: a later one over it is made
    follower.Update(2100000, 1100.0 - 2500.0, true, Host(kOffset + 2100000, 3099.0), kOffset, 0);
    follower.Update(2300000, 1300.0 - 2500.0, true, Host(kOffset + 2300000, 3299.0), kOffset, 0);
    CHECK(follower.Jumps() == 2);
    CHECK(std::abs(follower.ErrorMs()) <= 1.0);
}

TEST_CASE("lan follower: a host song behind the guest's by over the limit is refused too") {
    Follower follower(0.01, 150.0, 2000.0);
    CHECK(follower.Update(1000000, 9000.0, true, Host(kOffset + 1000000, 4000.0), kOffset, 0) ==
          0.0);
    REQUIRE(follower.RefusedMs().has_value());
    CHECK(*follower.RefusedMs() == doctest::Approx(-5000.0));
}

TEST_CASE("lan follower: a non-finite input holds the correction") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    Follower follower(0.01, 150.0);
    CHECK(follower.Update(0, 990.0, true, Host(kOffset, 1000.0), kOffset, 0) ==
          doctest::Approx(10.0));
    REQUIRE(follower.Jumps() == 1);
    int64_t t = 0;
    for (const HostSongTime host :
         {Host(kOffset, nan), Host(kOffset, inf), Host(kOffset, 1000.0, true, nan)}) {
        t += 10000;
        CHECK(follower.Update(t, 990.0, true, host, kOffset, 0) == doctest::Approx(10.0));
    }
    t += 10000;
    CHECK(follower.Update(t, nan, true, Host(kOffset + t, 1000.0), kOffset, 0) ==
          doctest::Approx(10.0));
    t += 10000;
    CHECK(follower.Update(t, 990.0, true, Host(kOffset + t, 1000.0), kOffset, -inf) ==
          doctest::Approx(10.0));
    CHECK(follower.Jumps() == 1);
    CHECK(std::isfinite(follower.ErrorMs()));
    CHECK(std::isfinite(follower.WorstErrorMs()));
    // and nothing is refused or jumped on a fresh one either
    Follower fresh(0.01, 150.0, 2000.0);
    CHECK(fresh.Update(0, nan, true, Host(kOffset, 1000.0), kOffset, 0) == 0.0);
    CHECK(fresh.Jumps() == 0);
    CHECK_FALSE(fresh.RefusedMs().has_value());
}

TEST_CASE("lan follower: the hold counts only time followed, not a pause") {
    Follower follower(0.01, 150.0);
    follower.Update(0, 0, true, Host(kOffset, 0), kOffset, 0);
    // 100 ms over 50 ms, then 1 s with the host not playing
    for (int64_t t = 10000; t <= 100000; t += 10000) {
        follower.Update(t, t / 1000.0 - 60.0, true, Host(kOffset + t, t / 1000.0), kOffset, 0);
    }
    follower.Update(600000, 540.0, true, Host(kOffset + 600000, 600.0, false), kOffset, 0);
    // followed again: the hold starts over, so the jump is 150 ms on, not at once
    for (int64_t t = 1100000; t <= 1250000; t += 10000) {
        follower.Update(t, t / 1000.0 - 60.0, true, Host(kOffset + t, t / 1000.0), kOffset, 0);
        CHECK(follower.Jumps() == (t < 1250000 ? 1 : 2));
    }
}

namespace {

// A guest's song time standing still for 1.5 s (an audio device stall) while the
// host's runs on, then catching up all at once, at `frame_us` a frame; returns the
// jumps over the whole song and the error at its end
struct FreezeResult {
    int jumps;
    double end_error_ms;
};

FreezeResult Freeze(Follower follower, int64_t frame_us) {
    int64_t t = 0;
    double guest_ms = 0;
    auto step = [&](bool frozen) {
        t += frame_us;
        guest_ms = frozen ? guest_ms : t / 1000.0;
        follower.Update(t, guest_ms, true, Host(kOffset + t, t / 1000.0), kOffset, 0);
    };
    for (int i = 0; i < 300; ++i) step(false);
    for (int64_t frozen = 0; frozen < 1500000; frozen += frame_us) step(true);
    for (int i = 0; i < 300; ++i) step(false);
    return {follower.Jumps(), follower.ErrorMs()};
}

}  // namespace

TEST_CASE("lan follower: a 1.5 s freeze jumps at most 8 times with a 150 ms hold") {
    for (const int64_t frame_us : {16667LL, 31250LL}) {
        CAPTURE(frame_us);
        const FreezeResult held = Freeze(Follower(0.01, 150.0), frame_us);
        CHECK(held.jumps <= 8);
        CHECK(std::abs(held.end_error_ms) <= 1.0);
        // without the hold, the same freeze jumps every few frames
        CHECK(Freeze(Follower(0.01), frame_us).jumps > 15);
    }
}

TEST_CASE("lan window mean: nothing until a whole second has passed") {
    WindowMean mean;
    mean.Add(0, 2.0);
    mean.Add(500000, 4.0);
    CHECK_FALSE(mean.Last().has_value());
    CHECK(mean.WorstAbs() == 0.0);
    // the next second's first sample closes the first: (2 + 4) / 2
    mean.Add(1000000, 10.0);
    REQUIRE(mean.Last().has_value());
    CHECK(*mean.Last() == doctest::Approx(3.0));
    CHECK(mean.WorstAbs() == doctest::Approx(3.0));
}

TEST_CASE("lan window mean: the worst is the largest mean either way, not a sample") {
    WindowMean mean;
    // second 1: one spike of 20 among zeros
    for (int i = 0; i < 10; ++i) mean.Add(i * 100000, i == 3 ? 20.0 : 0.0);
    // second 2: a steady -6
    for (int i = 10; i < 20; ++i) mean.Add(i * 100000, -6.0);
    mean.Add(2000000, 0.0);
    CHECK(*mean.Last() == doctest::Approx(-6.0));
    CHECK(mean.WorstAbs() == doctest::Approx(6.0));
}

TEST_CASE("lan window mean: a gap closes the window it was in; Reset forgets") {
    WindowMean mean;
    mean.Add(0, 5.0);
    // nothing for 4 s (a pause): the window closes with its one sample
    mean.Add(4000000, 1.0);
    CHECK(*mean.Last() == doctest::Approx(5.0));
    mean.Add(4500000, 3.0);
    mean.Add(5000000, 0.0);
    CHECK(*mean.Last() == doctest::Approx(2.0));
    CHECK(mean.WorstAbs() == doctest::Approx(5.0));
    mean.Reset();
    CHECK_FALSE(mean.Last().has_value());
    CHECK(mean.WorstAbs() == 0.0);
}