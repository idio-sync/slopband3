// Checks LAN Play's clock estimate and song-time follower (src/Net/lan_clock.cpp).

#include <doctest/doctest.h>
#include <cmath>
#include <cstdint>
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