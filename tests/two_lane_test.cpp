// Checks how a five-lane chart becomes a two-lane one
// (src/Hooks/two_lane_model.h): chords are both lanes, single notes follow the
// tune, fast different ones alternate; and which note a roll is read off.

#include <doctest/doctest.h>
#include <string>
#include <string_view>
#include <vector>
#include "src/Hooks/two_lane_model.h"

using namespace band3::two_lanes;

namespace {

// Notes `gap` ms apart, a word each: g r y b o, several for a chord, p for an
// open note, - for one with no lanes, . for nothing there. Their lanes come
// back as L, R, B(oth) and - (none).
std::string Lanes(std::string_view chart, float gap) {
    std::vector<Note> notes;
    Note note;
    bool any = false;
    float ms = 0;
    const auto end = [&] {
        if (any) notes.push_back(note);
        note = {};
        any = false;
        ms += gap;
    };
    for (const char c : chart) {
        if (c == ' ') {
            end();
            continue;
        }
        if (c == '.') continue;
        any = true;
        note.ms = ms;
        if (c == 'p') {
            note.slots = 1;
            note.open = true;
        } else if (c != '-') {
            note.slots |= 1u << std::string_view("grybo").find(c);
        }
    }
    end();
    std::string out;
    for (const uint32_t slots : Reduce(notes)) {
        out += slots == kBoth ? 'B' : slots == kLeft ? 'L' : slots == kRight ? 'R' : '-';
    }
    return out;
}

constexpr float kSlow = 400;
constexpr float kQuick = 100;

}

TEST_CASE("the lanes are red and blue") {
    CHECK(kLeft == 1u << 1);
    CHECK(kRight == 1u << 3);
}

TEST_CASE("chords are both lanes, and a note with no lanes keeps none") {
    CHECK(Lanes("gr rb gyo", kSlow) == "BBB");
    CHECK(Lanes("g - o", kSlow) == "L-R");
}

TEST_CASE("a slow tune goes right as it rises and left as it falls") {
    CHECK(Lanes("g r y r g", kSlow) == "LRRLL");
    CHECK(Lanes("o b y b o", kSlow) == "RLLRR");
}

TEST_CASE("a repeated note stays in its lane, at any speed") {
    CHECK(Lanes("g g g g", kQuick) == "LLLL");
    CHECK(Lanes("o o o o", kSlow) == "RRRR");
    CHECK(Lanes("g r r r", kQuick) == "LRRR");
}

TEST_CASE("fast runs and trills alternate, whichever way they go") {
    CHECK(Lanes("g r y b o", kQuick) == "LRLRL");
    CHECK(Lanes("o b y r g", kQuick) == "RLRLR");
    CHECK(Lanes("r y r y r y", kQuick) == "LRLRLR");
}

TEST_CASE("the first note starts on the side the next one crosses from") {
    CHECK(Lanes("y y b", kSlow) == "LLR");
    CHECK(Lanes("y y r", kSlow) == "RRL");
    CHECK(Lanes("b o", kSlow) == "LR");
    // on its own, by where it is
    CHECK(Lanes("g", kSlow) == "L");
    CHECK(Lanes("o", kSlow) == "R");
}

TEST_CASE("a chord or a rest starts the tune afresh") {
    CHECK(Lanes("g r gr o b", kSlow) == "LRBRL");
    CHECK(Lanes("g o . . . . o", kSlow) == "LRR");
    CHECK(Lanes("o r . . . . o", kSlow) == "RLR");
}

TEST_CASE("an open note is below green") {
    CHECK(Lanes("p g p g", kSlow) == "LRLR");
    CHECK(Lanes("g p", kSlow) == "RL");
}

TEST_CASE("no notes, no lanes") { CHECK(Reduce({}).empty()); }

TEST_CASE("a roll is read off its last note to have started") {
    const std::vector<int> ticks{0, 480, 600, 720};
    const auto at = [&](int tick) {
        return RollNote(static_cast<int>(ticks.size()), [&](int i) { return ticks[i]; }, tick);
    };
    CHECK(at(480) == 1);
    CHECK(at(599) == 2);  // the parser's slack before a note
    CHECK(at(650) == 2);
    CHECK(at(9999) == 3);
    CHECK(at(-50) == 0);
    CHECK(RollNote(0, [](int) { return 0; }, 10) == -1);
}
