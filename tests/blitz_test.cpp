// Checks Blitz's rules (src/Hooks/blitz_model.h): drums on two lanes, where the
// checkpoints are, each part's multiplier and the cap, streak bonuses, and how
// the star scores are scaled.

#include <doctest/doctest.h>
#include <string>
#include <string_view>
#include <vector>
#include "src/Hooks/blitz_model.h"

using namespace band3::blitz;
using band3::two_lanes::kBoth;
using band3::two_lanes::kLeft;
using band3::two_lanes::kRight;
using band3::two_lanes::Note;

namespace {

// Drum notes `gap` ms apart, a word each: k kick, s snare, y b g the cymbals
// and toms, several for hits together. Their lanes as L, R and B(oth).
std::string Drums(std::string_view chart, float gap) {
    std::vector<Note> notes(1);
    for (const char c : chart) {
        if (c == ' ') {
            notes.push_back({.ms = static_cast<float>(notes.size()) * gap});
        } else {
            notes.back().slots |= 1u << std::string_view("ksybg").find(c);
        }
    }
    std::string out;
    for (const uint32_t lanes : ReduceDrums(notes)) {
        out += lanes == kLeft ? 'L' : lanes == kRight ? 'R' : lanes == kBoth ? 'B' : '-';
    }
    return out;
}

// a note every `every` ms from `from` to `to`
std::vector<ChartNote> Notes(float from, float to, float every, int lanes = 1) {
    std::vector<ChartNote> notes;
    for (float ms = from; ms < to; ms += every) notes.push_back({ms, lanes});
    return notes;
}

// four parts, all playing all of a two minute song, in 20 second stretches
Charts Band() {
    Charts charts;
    for (auto& part : charts) part = Notes(0, 120000, 250);
    return charts;
}
std::vector<float> Every20s() { return {0, 20000, 40000, 60000, 80000, 100000}; }

}  // namespace

TEST_CASE("blitz: drums go kick left, snare right, whatever is hit with them") {
    CHECK(Drums("k s k s", 400) == "LRLR");
    CHECK(Drums("ky y sy y ky y sy y", 300) == "LLRLLLRL");
    CHECK(Drums("ks kg kb sg", 400) == "BBBR");
    // alone, yellow left and the others right
    CHECK(Drums("y b g y", 400) == "LRRL");
}

TEST_CASE("blitz: drums hit over and over fast change sides") {
    CHECK(Drums("s s s s", 120) == "RLRL");
    CHECK(Drums("y y y y", 120) == "LRLR");
    CHECK(Drums("s s s s", 400) == "RRRR");
    // a foot has the one side
    CHECK(Drums("k k k", 120) == "LLL");
}

TEST_CASE("blitz: notes hit together are one") {
    CHECK(HitTogether({}).empty());
    const std::vector<int> ticks{0, 0, 0, 120, 123, 240, 249, 250, 251};
    CHECK(HitTogether(ticks) == std::vector<size_t>{0, 0, 0, 3, 3, 5, 5, 7, 7});
}

TEST_CASE("blitz: a roll is one lane") {
    std::vector<uint32_t> lanes{kLeft, kRight, kLeft, kRight, kLeft, kBoth};
    HoldRolls(std::vector<uint32_t>{0, 6, 6, 6, 0, 6}, lanes);
    CHECK(lanes == std::vector<uint32_t>{kLeft, kRight, kRight, kRight, kLeft, kBoth});
    // one roll straight after another starts afresh
    lanes = {kLeft, kRight, kLeft, kRight};
    HoldRolls(std::vector<uint32_t>{2, 2, 4, 4}, lanes);
    CHECK(lanes == std::vector<uint32_t>{kLeft, kLeft, kLeft, kLeft});
}

TEST_CASE("blitz: checkpoints are the song's sections, short ones joined") {
    const std::vector<float> sections{2000, 10000, 20000, 25000, 36000, 60000, 70000};
    CHECK(PlanStretches(sections, 80000) == std::vector<float>{0, 20000, 36000, 60000});
    CHECK(PlanStretches({}, 80000) == std::vector<float>{0});
}

TEST_CASE("blitz: a part's multiplier goes up with its own notes, to the cap") {
    Run run(Band(), Every20s());
    // 80 notes a part in each stretch: 5 a multiplier
    REQUIRE(run.Needed() == 5);
    run.Hit(kBass, 4);
    CHECK(run.Level(kBass) == 1);
    CHECK(run.Fill(kBass) == 4);
    run.Hit(kBass, 1);
    CHECK(run.Level(kBass) == 2);
    CHECK(run.Fill(kBass) == 0);
    CHECK(run.Level(kDrums) == 1);
    run.Hit(kBass, 100);
    CHECK(run.Level(kBass) == 4);
    CHECK(run.AtCap(kBass));
    CHECK(run.Fill(kBass) == run.Needed());
}

TEST_CASE("blitz: a checkpoint's cap is the lowest part's multiplier plus three") {
    Run run(Band(), Every20s());
    for (int p = 0; p < kParts; p++) run.Hit(p, 100);
    CHECK_FALSE(run.Advance(19999));
    CHECK(run.Advance(20000));
    CHECK(run.Cap() == 7);
    CHECK(run.Stretch() == 1);
    // one part left at 4x holds it at 7x
    for (int p = kBass; p < kParts; p++) run.Hit(p, 100);
    CHECK(run.Advance(40000));
    CHECK(run.Cap() == 7);
    // and raised to 6x, 9x
    run.Hit(kDrums, 10);
    CHECK(run.Lowest() == 6);
    CHECK(run.Advance(60000));
    CHECK(run.Cap() == 9);

    run.Reset();
    CHECK(run.Cap() == kFirstCap);
    CHECK(run.Level(kGuitar) == 1);
    CHECK(run.Stretch() == 0);
    // a part never touched keeps the cap where it started
    run.Hit(kDrums, 100);
    run.Advance(20000);
    CHECK(run.Cap() == kFirstCap);
}

TEST_CASE("blitz: a part with next to nothing in a stretch doesn't hold the cap") {
    Charts charts = Band();
    charts[kKeys] = Notes(40000, 60000, 250);
    Run run(charts, Every20s());
    CHECK(run.Resting(kKeys));
    CHECK_FALSE(run.Resting(kDrums));
    for (int p = 0; p < kKeys; p++) run.Hit(p, 200);
    run.Advance(20000);
    CHECK(run.Cap() == 7);
    // and is brought up level with the rest
    CHECK(run.Level(kKeys) == 4);
    run.Advance(40000);
    CHECK_FALSE(run.Resting(kKeys));
}

TEST_CASE("blitz: changing parts stops at the ends and passes over ones the song hasn't") {
    Charts charts = Band();
    charts[kGuitar].clear();
    Run run(charts, Every20s());
    CHECK_FALSE(run.Has(kGuitar));
    CHECK(run.Step(kBass, 1) == kKeys);
    CHECK(run.Step(kKeys, 1) == kKeys);
    CHECK(run.Step(kKeys, -2) == kDrums);
    CHECK(run.Step(kDrums, -1) == kDrums);
    CHECK(run.Step(kBass, 0) == kBass);
}

TEST_CASE("blitz: a long streak pays, more each time") {
    Run run(Band(), Every20s());
    CHECK(run.Streak(29) == 0);
    CHECK_FALSE(run.OnFire());
    CHECK(run.Streak(30) == kBonusPoints);
    CHECK(run.OnFire());
    CHECK(run.Streak(39) == 0);
    CHECK(run.Streak(40) == 2 * kBonusPoints);
    // broken, it starts over
    CHECK(run.Streak(0) == 0);
    CHECK_FALSE(run.OnFire());
    CHECK(run.Streak(31) == kBonusPoints);
}

TEST_CASE("blitz: a streak's bonuses stay well under what its notes score") {
    Run run(Band(), Every20s());
    int paid = 0;
    for (int streak = 1; streak <= 500; streak++) paid += run.Streak(streak);
    // at 25 a note and the first cap
    CHECK(paid > 0);
    CHECK(paid < 500 * 25 * kFirstCap / 2);
}

TEST_CASE("blitz: how far through the stretch the song is") {
    Run run(Band(), Every20s());
    CHECK(run.StretchDone(5000) == doctest::Approx(0.25));
    run.Advance(100000);
    CHECK(run.Stretch() == 5);
    CHECK(run.StretchDone(119750) == doctest::Approx(1.0));
}

TEST_CASE("blitz: star scores ask for more the higher the multipliers can go") {
    const double whole = StarScale(Band(), Every20s(), kGuitar, 4);
    const double no_checkpoints = StarScale(Band(), {0}, kGuitar, 4);
    MESSAGE("scale: ", whole, " without checkpoints: ", no_checkpoints);
    CHECK(whole > 1.5);
    // the cap is 4x + 3x a checkpoint, so never past 19x here
    CHECK(whole < 19.0 / 4);
    CHECK(no_checkpoints < 1.0);
    CHECK(no_checkpoints > 0.7);
    // without the part, or with an empty song, the game's own
    Charts none;
    CHECK(StarScale(none, {0}, kGuitar, 4) == 1);
}

TEST_CASE("blitz: a run of an empty song does nothing") {
    Run run;
    CHECK_FALSE(run.Advance(1000));
    CHECK(run.Needed() == 1);
    run.Hit(kDrums, 5);
    CHECK(run.Level(kDrums) == 1);
    CHECK(run.Step(kGuitar, 1) == kGuitar);
}

TEST_CASE("blitz: the parts the song has are side by side, with no gaps") {
    Charts charts = Band();
    charts[kBass].clear();
    const Run run(charts, Every20s());
    CHECK(run.Place(kDrums) == 0);
    CHECK(run.Place(kGuitar) == 1);
    CHECK(run.Place(kKeys) == 2);
    CHECK(Run(Band(), Every20s()).Place(kKeys) == 3);
    CHECK(run.Middle(kGuitar) == doctest::Approx(0));
    CHECK(run.Middle(kKeys) == doctest::Approx(-1));
    CHECK(Run(Band(), Every20s()).Middle(kDrums) == doctest::Approx(1.5));
}

TEST_CASE("blitz: the road slides from where it was to the part's") {
    CHECK(SlideLeft(-2, 0) == doctest::Approx(-2));
    CHECK(SlideLeft(-2, kSlideMs / 2) == doctest::Approx(-1));
    CHECK(SlideLeft(-2, kSlideMs) == doctest::Approx(0));
    CHECK(SlideLeft(1, 1e9f) == doctest::Approx(0));
    CHECK(SlideLeft(1, -5) == doctest::Approx(1));
}

TEST_CASE("blitz: the camera stays near the middle of the roads") {
    // on the middle road it's right over it, and between two it leans to the part's
    CHECK(CameraAt(0, 0) == doctest::Approx(0));
    CHECK(CameraAt(0, 1.5f) == doctest::Approx(1.5f * (1 - kFollow)));
    CHECK(CameraAt(0, -1.5f) == doctest::Approx(-1.5f * (1 - kFollow)));
    // changing parts starts from where it was: from the first of four to the last
    CHECK(3 + CameraAt(-3, -1.5f) == doctest::Approx(CameraAt(0, 1.5f)));
}

TEST_CASE("blitz: the ladder climbs with the parts") {
    // at the start: 1x at the bottom, room over the first cap
    Ladder ladder = LadderFor(1, 4, 4);
    CHECK(ladder.bottom == 1);
    CHECK(ladder.top == 5);
    CHECK(ladder.Row(1) == 4);
    CHECK(ladder.Row(4) == 1);
    // the row the checkpoint would open is on it, and so is the lowest part
    ladder = LadderFor(4, 4, 7);
    CHECK(ladder.Row(7) >= 0);
    CHECK(ladder.Row(7) != ladder.Row(6));
    CHECK(ladder.Row(4) == 4);
    // one left far behind stays on the last row, and the cap in sight
    ladder = LadderFor(1, 10, 10);
    CHECK(ladder.Row(10) == 0);
    CHECK(ladder.Row(1) == kLadderRows - 1);
    // no parts that count
    CHECK(LadderFor(0, 4, 4).bottom == 1);
}
