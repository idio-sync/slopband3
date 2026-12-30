// Checks src/Audio/music_readahead.h: which bytes of a song are read ahead of
// the game's own reads of it.

#include <doctest/doctest.h>

#include "src/Audio/music_readahead.h"

using band3::audio::ReadAheadPlan;

namespace {
constexpr uint64_t kBlock = 64 << 10;
}

TEST_CASE("a song read block by block is always ready ahead of the game") {
    ReadAheadPlan plan;
    const uint64_t start = 700'000'000;
    CHECK_FALSE(plan.Read("ark", start, kBlock, 0));  // one read says nothing
    uint64_t ready = start + kBlock, asked = 0;
    for (uint64_t i = 1; i < 1000; i++) {
        const uint64_t at = start + i * kBlock;
        // the first two reads apart, the game's reads are of bytes asked for
        if (i > 1) CHECK(at + kBlock <= ready);
        else ready = at + kBlock;
        if (const auto range = plan.Read("ark", at, kBlock, i * 0.6)) {
            CHECK(range->begin == ready);  // each byte once
            CHECK(range->end > range->begin);
            CHECK(range->end <= at + kBlock + ReadAheadPlan::kMostAhead);
            ready = range->end;
            asked++;
        }
    }
    // in large pieces once under way: 62 MB of song in some 30, seconds apart
    CHECK(asked < 40);
    CHECK(ready >= start + 1000 * kBlock + ReadAheadPlan::kMostAhead / 2 - kBlock);
}

TEST_CASE("reads here and there aren't read ahead of") {
    ReadAheadPlan plan;
    for (uint64_t i = 0; i < 20; i++) CHECK_FALSE(plan.Read("ark", i * 50'000'000, kBlock, 0));
    CHECK_FALSE(plan.Read("ark", 7'000'000, 0, 0));
}

TEST_CASE("a short run is read a little ahead of") {
    ReadAheadPlan plan;
    CHECK_FALSE(plan.Read("ark", 0, kBlock, 0));
    const auto range = plan.Read("ark", kBlock, kBlock, 0);
    REQUIRE(range);
    CHECK(*range == ReadAheadPlan::Range{2 * kBlock, 6 * kBlock});
}

TEST_CASE("another file's reads between a song's don't end its stream") {
    ReadAheadPlan plan;
    uint64_t asked = 0;
    for (uint64_t i = 0; i < 200; i++) {
        if (plan.Read("song", i * kBlock, kBlock, i * 0.6)) asked++;
        CHECK_FALSE(plan.Read("ark", (i + 1) * 9'000'000, kBlock, i * 0.6));
        CHECK_FALSE(plan.Read("other", (i + 1) * 9'000'000, kBlock, i * 0.6));
    }
    CHECK(asked > 3);
}

TEST_CASE("a skipped block carries on, a seek starts over") {
    ReadAheadPlan plan;
    plan.Read("song", 0, kBlock, 0);
    CHECK(plan.Read("song", 3 * kBlock, kBlock, 0));
    CHECK_FALSE(plan.Read("song", 90'000'000, kBlock, 0));
    CHECK(plan.Read("song", 90'000'000 + kBlock, kBlock, 0));
}

TEST_CASE("what was ready long ago is read again") {
    ReadAheadPlan plan;
    uint64_t at = 0;
    double now = 0;
    for (; at < 10 * ReadAheadPlan::kMostAhead; at += kBlock, now += 0.6)
        plan.Read("ark", at, kBlock, now);
    // the next song's audio follows this one's, minutes later
    const auto range = plan.Read("ark", at, kBlock, now + 60);
    REQUIRE(range);
    CHECK(*range == ReadAheadPlan::Range{at + kBlock, at + kBlock + ReadAheadPlan::kMostAhead});
}
