// Checks who gets which sign-up when a queued song starts (src/Party/band_picks.cpp).

#include <doctest/doctest.h>
#include "src/Party/band_picks.h"

using namespace band3::party_queue;

namespace {

constexpr int kDrumKit = 0, kGuitar = 1, kMic = 2, kKeyboard = 3, kProGuitar = 4;
constexpr int kAnn = 1, kBo = 2, kCy = 3;
constexpr int kEasy = 0, kHard = 2, kExpert = 3;

using Players = std::array<BandMember, Remote::kPlayers>;

BandMember Choosing(int controller) {
    BandMember m;
    m.place.known = m.place.joined = true;
    m.controller = controller;
    return m;
}

BandMember Playing(int controller, int track) {
    BandMember m = Choosing(controller);
    m.track = track;
    m.picked = true;
    return m;
}

void SignUp(Entry& entry, Part part, int guest, int difficulty = kNoDifficulty) {
    entry.At(part) = {guest, false, static_cast<int8_t>(difficulty)};
}

}  // namespace

TEST_CASE("Each controller gets the sign-up for its instrument") {
    Entry entry;
    SignUp(entry, Part::kVocals, kAnn, kEasy);
    SignUp(entry, Part::kDrums, kBo, kExpert);
    SignUp(entry, Part::kGuitar, kCy);
    const Players band{Choosing(kGuitar), Choosing(kDrumKit), Choosing(kMic), {}};
    const BandPicks picks = PickParts(entry, band, {});
    CHECK(picks[0] == BandPick{Part::kGuitar, false, kNoDifficulty});
    CHECK(picks[1] == BandPick{Part::kDrums, false, kExpert});
    CHECK(picks[2] == BandPick{Part::kVocals, false, kEasy});
    CHECK_FALSE(picks[3]);
}

TEST_CASE("A player nobody signed up for chooses") {
    Entry entry;
    SignUp(entry, Part::kGuitar, kAnn, kHard);
    const Players band{Choosing(kGuitar), Choosing(kGuitar), Choosing(kDrumKit), Choosing(kProGuitar)};
    const BandPicks picks = PickParts(entry, band, {});
    CHECK(picks[0]);
    CHECK_FALSE(picks[1]);
    CHECK_FALSE(picks[2]);
    CHECK_FALSE(picks[3]);
}

TEST_CASE("Two guitars take guitar then bass, unless whose they are is known") {
    Entry entry;
    SignUp(entry, Part::kGuitar, kAnn, kHard);
    SignUp(entry, Part::kBass, kBo, kEasy);
    const Players band{Choosing(kGuitar), Choosing(kGuitar), {}, {}};
    BandPicks picks = PickParts(entry, band, {});
    CHECK(picks[0]->part == Part::kGuitar);
    CHECK(picks[1]->part == Part::kBass);
    // one known is enough to place the other
    picks = PickParts(entry, band, {kBo, 0, 0, 0});
    CHECK(picks[0] == BandPick{Part::kBass, false, kEasy});
    CHECK(picks[1] == BandPick{Part::kGuitar, false, kHard});
}

TEST_CASE("A part someone has chosen isn't given again") {
    Entry entry;
    SignUp(entry, Part::kGuitar, kAnn);
    SignUp(entry, Part::kBass, kBo);
    const Players band{Playing(kGuitar, 1), Choosing(kGuitar), {}, {}};
    const BandPicks picks = PickParts(entry, band, {});
    CHECK_FALSE(picks[0]);
    CHECK(picks[1]->part == Part::kBass);
    // the last song's part is no choice
    Players again = band;
    again[0].picked = false;
    CHECK(PickParts(entry, again, {})[0]->part == Part::kGuitar);
}

TEST_CASE("Keys go to a keyboard, or a guitar without one") {
    Entry entry;
    SignUp(entry, Part::kKeys, kAnn);
    CHECK(PickParts(entry, Players{Choosing(kGuitar), {}, {}, {}}, {})[0]->part == Part::kKeys);
    const BandPicks picks = PickParts(entry, Players{Choosing(kGuitar), Choosing(kKeyboard), {}, {}}, {});
    CHECK_FALSE(picks[0]);
    CHECK(picks[1]->part == Part::kKeys);
}

TEST_CASE("Nobody with an instrument is made the singer") {
    Entry entry;
    SignUp(entry, Part::kVocals, kBo, kEasy);
    const Players band{Choosing(kGuitar), Choosing(kDrumKit), Choosing(kKeyboard), Choosing(kProGuitar)};
    CHECK(PickParts(entry, band, {}) == BandPicks{});
    // not even one Bo has played on
    CHECK(PickParts(entry, band, {kBo, 0, 0, 0}) == BandPicks{});
    // the guitar still gets what's signed up for on it
    SignUp(entry, Part::kGuitar, kAnn, kHard);
    CHECK(PickParts(entry, band, {})[0] == BandPick{Part::kGuitar, false, kHard});
}

TEST_CASE("Vocals are signed up for by the lead or a harmony, at the first difficulty said") {
    Entry entry;
    SignUp(entry, Part::kGuitar, kAnn, kHard);
    CHECK_FALSE(VocalsSignUp(entry));
    SignUp(entry, Part::kVocals, kBo);
    CHECK(VocalsSignUp(entry) == kNoDifficulty);
    SignUp(entry, Part::kHarm2, kCy, kExpert);
    CHECK(VocalsSignUp(entry) == kExpert);
}

TEST_CASE("Anyone on a harmony makes it harmonies") {
    Entry entry;
    SignUp(entry, Part::kVocals, kAnn);
    SignUp(entry, Part::kHarm2, kBo, kHard);
    const Players band{Choosing(kMic), {}, {}, {}};
    CHECK(PickParts(entry, band, {})[0] == BandPick{Part::kVocals, true, kHard});
}

TEST_CASE("The controllers' guests follow the songs") {
    Entry entry;
    SignUp(entry, Part::kGuitar, kAnn);
    SignUp(entry, Part::kBass, kBo);
    PadGuests guests{};
    NotePadGuests(entry, Players{Playing(kGuitar, 2), Playing(kGuitar, 1), {}, {}}, guests);
    CHECK(guests == PadGuests{kBo, kAnn, 0, 0});
    // Ann takes the first; nobody's on two, and an empty instrument changes nothing
    Entry next;
    SignUp(next, Part::kGuitar, kAnn);
    NotePadGuests(next, Players{Playing(kGuitar, 1), Playing(kGuitar, 2), {}, {}}, guests);
    CHECK(guests == PadGuests{kAnn, 0, 0, 0});
}
