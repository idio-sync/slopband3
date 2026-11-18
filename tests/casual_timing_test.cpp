// Checks casual timing's window maths (src/Hooks/casual_timing_model.h): when
// a note counts as missed, and which note an input is judged against, with a
// minimum window on top of Rock Band 3's shrinking one.

#include <doctest/doctest.h>
#include "src/Hooks/casual_timing_model.h"

using namespace band3::casual_timing;

TEST_CASE("the minimum window never goes past the track's own") {
    CHECK(Floor(150, 100) == 100);
    CHECK(Floor(70, 100) == 70);
    CHECK(Floor(0, 100) == 0);
    CHECK(Floor(-5, 100) == 0);
}

TEST_CASE("a note's late side shrinks no further than the minimum") {
    // stock: half way to a note 100 ms later
    CHECK(PassTime(0, 100, true, 100, 0, 0) == doctest::Approx(50));
    CHECK(PassTime(0, 100, true, 100, 0, 70) == doctest::Approx(70));
    // the minimum at the track's window: no shrinking
    CHECK(PassTime(0, 100, true, 100, 0, 100) == doctest::Approx(100));
    // far apart notes keep the track's window
    CHECK(PassTime(0, 100, true, 300, 0, 70) == doctest::Approx(100));
    // the song's last note
    CHECK(PassTime(0, 100, false, 0, 0, 70) == doctest::Approx(100));
    // the player's sync offset moves the half way point as the game does
    CHECK(PassTime(1000, 90, true, 1100, 10, 0) == doctest::Approx(1040));
    CHECK(PassTime(1000, 90, true, 1100, 10, 70) == doctest::Approx(1060));
}

TEST_CASE("an input goes to the earliest note still in its window") {
    const Gem two[] = {{0, false, true, 1}, {100, false, true, 1}};
    // 60 ms after the first note, which a 70 ms minimum keeps open
    CHECK(Pick(two, 2, 0, 60, 100, 70) == 0);
    // stock: past half way the first note's window has closed
    CHECK(Pick(two, 2, 0, 60, 100, 0) == 1);
    // 80 ms after: past the minimum too
    CHECK(Pick(two, 2, 0, 80, 100, 70) == 1);
    // early for the second note, the first still open
    CHECK(Pick(two, 2, 0, 30, 100, 70) == 0);
}

TEST_CASE("played and unplayable notes are skipped") {
    const Gem played[] = {{0, true, true, 1}, {100, false, true, 1}};
    CHECK(Pick(played, 2, 0, 60, 100, 70) == 1);
    const Gem unplayable[] = {{0, false, false, 1}, {100, false, true, 1}};
    CHECK(Pick(unplayable, 2, 0, 60, 100, 70) == 1);
    // notes before `first` have passed already
    const Gem two[] = {{0, false, true, 1}, {100, false, true, 1}};
    CHECK(Pick(two, 2, 1, 60, 100, 70) == 1);
}

TEST_CASE("a drum hit goes to the earliest note on its pad") {
    const Gem drums[] = {{0, false, true, 0b001}, {100, false, true, 0b010}};
    // the second pad, 40 ms after the first note: early for the second
    CHECK(Pick(drums, 2, 0, 40, 100, 70, 1) == 1);
    CHECK(Pick(drums, 2, 0, 40, 100, 70, 0) == 0);
    // no note on this pad in reach
    CHECK(Pick(drums, 2, 0, 40, 100, 70, 2) == -1);
    // a chord: two notes at once, the hit's pad decides
    const Gem chord[] = {{0, false, true, 0b001}, {0, false, true, 0b100}};
    CHECK(Pick(chord, 2, 0, 10, 100, 70, 2) == 1);
}

TEST_CASE("on guitar only an earlier open note overrides the game's pick") {
    // nothing open: the game's nearest note
    CHECK(Choose(3, -1, -1) == 3);
    // an earlier note still open
    CHECK(Choose(3, 2, -1) == 2);
    // the game's nearest is a hammer-on just played: keep it, so a strum after
    // it stays harmless
    CHECK(Choose(3, 4, -1) == 3);
    CHECK(Choose(3, 3, -1) == 3);
}

TEST_CASE("on drums and Pro Keys the note on the pad wins") {
    CHECK(Choose(3, 4, 1) == 4);
    CHECK(Choose(3, 2, 1) == 2);
    CHECK(Choose(3, -1, 1) == 3);
}

TEST_CASE("nothing in reach") {
    const Gem two[] = {{0, false, true, 1}, {100, false, true, 1}};
    CHECK(Pick(two, 2, 0, 300, 100, 70) == -1);
    CHECK(Pick(two, 2, 0, -150, 100, 70) == -1);
    CHECK(Pick(two, 0, 0, 0, 100, 70) == -1);
}
