#include <doctest/doctest.h>
#include "src/Audio/song_mix.h"

using namespace band3::audio::song_mix;

TEST_CASE("a part at 100% leaves the game's level alone, and 0% is silence") {
    CHECK(FaderDb(100) == 0.0f);
    CHECK(FaderDb(50) == doctest::Approx(-6.02).epsilon(0.001));
    CHECK(FaderDb(10) == doctest::Approx(-20.0));
    CHECK(FaderDb(0) == kSilentDb);
    // lower is always quieter, down to silence
    for (int p = 1; p <= 100; p++) CHECK(FaderDb(p) > FaderDb(p - 1));
    // a value from outside the range is held to it
    CHECK(FaderDb(150) == 0.0f);
    CHECK(FaderDb(-5) == kSilentDb);
}

TEST_CASE("the game's audio types are the parts, and the rest is backing") {
    CHECK(PartOf(0) == Part::kDrums);
    CHECK(PartOf(1) == Part::kGuitar);
    CHECK(PartOf(2) == Part::kBass);
    CHECK(PartOf(3) == Part::kVocals);
    CHECK(PartOf(4) == Part::kKeys);
    CHECK(PartOf(5) == Part::kBacking);
    CHECK(PartOf(6) == Part::kBacking);
    CHECK(PartOf(0xFFFFFFFF) == Part::kBacking);
}
