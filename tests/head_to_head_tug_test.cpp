// Checks Tug of War's turns and meter (src/Hooks/head_to_head_tug.h): where
// turns come from (head-to-head markers, else practice sections), short turns
// joining the next, and how the meter moves and picks the winner.

#include <doctest/doctest.h>
#include "src/Hooks/head_to_head_tug.h"

using namespace band3::head_to_head::tug;

namespace {

// a note every `step` ticks in [from, to)
std::vector<int> Notes(int from, int to, int step) {
    std::vector<int> ticks;
    for (int t = from; t < to; t += step) ticks.push_back(t);
    return ticks;
}

}  // namespace

TEST_CASE("practice sections alternate from player 0") {
    const auto notes = Notes(0, 4000, 10);
    const std::vector<Boundary> sections = {{0}, {1000}, {2000}, {3000}};
    const auto turns = PlanTurns({}, sections, {notes, notes});
    REQUIRE(turns.size() == 4);
    CHECK(turns[0].owner == 0);
    CHECK(turns[1].owner == 1);
    CHECK(turns[2].owner == 0);
    CHECK(turns[3].owner == 1);
    CHECK(turns[0].start == INT_MIN);
    CHECK(turns[1].start == 1000);
    CHECK(turns[1].end == 2000);
    CHECK(turns[3].end == INT_MAX);
    CHECK(OwnerAt(turns, -50) == 0);
    CHECK(OwnerAt(turns, 1999) == 1);
    CHECK(OwnerAt(turns, 2000) == 0);
    CHECK(OwnerAt(turns, 99999) == 1);
}

TEST_CASE("a section with too few notes joins the next") {
    // 1000-1050 has 5 notes
    const auto notes = Notes(0, 4000, 10);
    const std::vector<Boundary> sections = {{0}, {1000}, {1050}, {3000}};
    const auto turns = PlanTurns({}, sections, {notes, notes});
    REQUIRE(turns.size() == 3);
    CHECK(turns[1].start == 1000);
    CHECK(turns[1].end == 3000);
    CHECK(turns[1].owner == 1);
    CHECK(turns[2].owner == 0);
}

TEST_CASE("a short section counts the player with fewer notes there") {
    // player 1 is on a lower difficulty with few notes in 1000-2000
    const auto many = Notes(0, 4000, 10);
    std::vector<int> few = Notes(0, 1000, 10);
    for (int t = 1000; t < 2000; t += 200) few.push_back(t);  // 5 notes
    for (int t = 2000; t < 4000; t += 10) few.push_back(t);
    const std::vector<Boundary> sections = {{0}, {1000}, {2000}, {3000}};
    const auto turns = PlanTurns({}, sections, {many, few});
    REQUIRE(turns.size() == 3);
    CHECK(turns[1].start == 1000);
    CHECK(turns[1].end == 3000);
}

TEST_CASE("a short last section joins the one before") {
    const auto notes = Notes(0, 3020, 10);  // 2 notes from 3000
    const std::vector<Boundary> sections = {{0}, {1000}, {2000}, {3000}};
    const auto turns = PlanTurns({}, sections, {notes, notes});
    REQUIRE(turns.size() == 3);
    CHECK(turns[2].start == 2000);
    CHECK(turns[2].end == INT_MAX);
}

TEST_CASE("no sections, or one turn, is no tug") {
    const auto notes = Notes(0, 4000, 10);
    CHECK(PlanTurns({}, {}, {notes, notes}).empty());
    CHECK(PlanTurns({}, {{0}}, {notes, notes}).empty());
    // two sections, one of them short: one turn
    CHECK(PlanTurns({}, {{0}, {3990}}, {notes, notes}).empty());
}

TEST_CASE("markers for both players give the turns their owners") {
    const auto notes = Notes(0, 6000, 10);
    // player 1 (owner 0) at 500, player 2 at 2000, player 1 at 3000, player 2 at 5000
    const std::vector<Boundary> markers = {{500, 0}, {2000, 1}, {3000, 0}, {5000, 1}};
    const std::vector<Boundary> sections = {{0}, {100}};
    const auto turns = PlanTurns(markers, sections, {notes, notes});
    REQUIRE(turns.size() == 4);
    CHECK(turns[0].owner == 0);
    CHECK(turns[0].start == INT_MIN);  // the notes before the first marker
    CHECK(turns[1].owner == 1);
    CHECK(turns[1].start == 2000);
    CHECK(turns[3].owner == 1);
}

TEST_CASE("markers of one owner in a row are one turn") {
    const auto notes = Notes(0, 6000, 10);
    const std::vector<Boundary> markers = {{0, 0}, {1000, 0}, {2000, 1}, {4000, 0}};
    const auto turns = PlanTurns(markers, {}, {notes, notes});
    REQUIRE(turns.size() == 3);
    CHECK(turns[0].end == 2000);
}

TEST_CASE("a marked turn with too few of its owner's notes joins the next") {
    const auto p0 = Notes(0, 6000, 10);
    std::vector<int> p1 = Notes(0, 2000, 10);
    p1.push_back(2100);  // player 2 has one note in 2000-3000
    for (int t = 3000; t < 6000; t += 10) p1.push_back(t);
    const std::vector<Boundary> markers = {{0, 0}, {2000, 1}, {3000, 0}, {5000, 1}};
    const auto turns = PlanTurns(markers, {}, {p0, p1});
    // 2000-3000 joins player 0's 3000-5000, which joins player 0's first turn
    REQUIRE(turns.size() == 2);
    CHECK(turns[0].owner == 0);
    CHECK(turns[0].end == 5000);
    CHECK(turns[1].owner == 1);
}

TEST_CASE("markers for one player only fall back to sections") {
    const auto notes = Notes(0, 4000, 10);
    const std::vector<Boundary> markers = {{0, 0}, {2000, 0}};
    const std::vector<Boundary> sections = {{0}, {1000}, {2000}};
    const auto turns = PlanTurns(markers, sections, {notes, notes});
    REQUIRE(turns.size() == 3);
    CHECK(turns[1].start == 1000);
}

TEST_CASE("the meter starts in the centre and needs both players") {
    CHECK(MeterAfter({}) == 0.0);
    CHECK(MeterAfter({{0, 10, 10}}) == 0.0);
    CHECK(MeterLeader(0.0) == -1);
}

TEST_CASE("the meter moves toward the better turn, by the difference in shares") {
    // player 0 100%, then player 1 0%: toward player 0 by a step
    CHECK(MeterAfter({{0, 10, 10}, {1, 0, 20}}) == doctest::Approx(-kMeterStep));
    // then player 0 50%: still better than player 1's turn, half a step more
    CHECK(MeterAfter({{0, 10, 10}, {1, 0, 20}, {0, 5, 10}}) ==
          doctest::Approx(-1.5 * kMeterStep));
    // then player 1 100%: back toward player 1 by half a step
    CHECK(MeterAfter({{0, 10, 10}, {1, 0, 20}, {0, 5, 10}, {1, 10, 10}}) ==
          doctest::Approx(-kMeterStep));
    // shares, not notes: 9 of 10 beats 80 of 100
    CHECK(MeterLeader(MeterAfter({{0, 80, 100}, {1, 9, 10}})) == 1);
}

TEST_CASE("equal turns leave it in the centre: a draw") {
    const std::vector<TurnResult> even = {{0, 9, 10}, {1, 18, 20}, {0, 27, 30}, {1, 9, 10}};
    CHECK(MeterLeader(MeterAfter(even)) == -1);
}

TEST_CASE("a turn with no notes is passed over") {
    CHECK(MeterAfter({{0, 10, 10}, {1, 0, 0}, {1, 0, 10}}) == doctest::Approx(-kMeterStep));
}

TEST_CASE("the meter as drawn stops at the ends, and still leans the same way") {
    std::vector<TurnResult> rout;
    for (int i = 0; i < 12; i++) rout.push_back({i % 2, i % 2 ? 10 : 0, 10});
    const double position = MeterAfter(rout);
    CHECK(position > 1.0);
    CHECK(MeterShown(position) == 1.0);
    CHECK(MeterLeader(position) == 1);
}
