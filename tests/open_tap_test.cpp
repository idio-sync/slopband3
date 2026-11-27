// Checks open and tap notes' chart reading and gem rules
// (src/Hooks/open_tap_model.h): the MIDI note and sysex ways of authoring
// them, which gems they make open or tap, and HOPOs next to an open note.

#include <doctest/doctest.h>
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include "src/Hooks/open_tap_model.h"

using namespace band3::open_tap;

namespace {

// builds one MTrk chunk's events, each at an absolute tick
class TrackBuilder {
public:
    explicit TrackBuilder(const std::string& name) { Meta(0, 0x03, name); }

    TrackBuilder& Note(uint32_t on, uint32_t off, uint8_t pitch) {
        events_.push_back({on, {char(0x90), char(pitch), char(100)}});
        events_.push_back({off, {char(0x80), char(pitch), char(0)}});
        return *this;
    }
    TrackBuilder& Text(uint32_t tick, const std::string& text) {
        Meta(tick, 0x01, text);
        return *this;
    }
    // Phase Shift's: 50 53 00 00 <difficulty> <type> <value> F7
    TrackBuilder& PhaseShift(uint32_t tick, uint8_t difficulty, uint8_t type, bool on) {
        std::string e = {char(0xF0), char(8), 0x50, 0x53, 0x00, 0x00, char(difficulty),
                         char(type), char(on ? 1 : 0), char(0xF7)};
        events_.push_back({tick, e});
        return *this;
    }

    TrackBuilder& Raw(uint32_t tick, const std::string& bytes) {
        events_.push_back({tick, bytes});
        return *this;
    }

    std::string Chunk() const {
        std::vector<Event> sorted = events_;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const Event& a, const Event& b) { return a.tick < b.tick; });
        std::string body;
        uint32_t now = 0;
        for (const Event& e : sorted) {
            Vlq(body, e.tick - now);
            now = e.tick;
            body += e.bytes;
        }
        Vlq(body, 0);
        body += std::string{char(0xFF), char(0x2F), char(0x00)};
        std::string chunk = "MTrk";
        Be32(chunk, static_cast<uint32_t>(body.size()));
        return chunk + body;
    }

private:
    struct Event {
        uint32_t tick;
        std::string bytes;
    };

    void Meta(uint32_t tick, uint8_t type, const std::string& text) {
        std::string e = {char(0xFF), char(type)};
        Vlq(e, static_cast<uint32_t>(text.size()));
        events_.push_back({tick, e + text});
    }
    static void Vlq(std::string& out, uint32_t v) {
        char buf[5];
        int n = 0;
        buf[n++] = char(v & 0x7F);
        while (v >>= 7) buf[n++] = char(0x80 | (v & 0x7F));
        while (n) out += buf[--n];
    }
    static void Be32(std::string& out, uint32_t v) {
        for (int s = 24; s >= 0; s -= 8) out += char((v >> s) & 0xFF);
    }

    std::vector<Event> events_;
};

std::string Midi(std::initializer_list<TrackBuilder> tracks) {
    std::string out = "MThd";
    out += std::string{0, 0, 0, 6, 0, 1, 0, char(tracks.size()), char(0x01), char(0xE0)};
    for (const TrackBuilder& t : tracks) out += t.Chunk();
    return out;
}

const Track& Find(const Chart& chart, const std::string& name) {
    for (const Track& t : chart.tracks) {
        if (t.name == name) return t;
    }
    FAIL("no track ", name);
    static Track none;
    return none;
}

}  // namespace

TEST_CASE("only PART GUITAR and PART BASS are read") {
    CHECK(IsPart("PART GUITAR"));
    CHECK(IsPart("PART BASS"));
    CHECK_FALSE(IsPart("PART KEYS"));
    CHECK_FALSE(IsPart("PART RHYTHM"));
    CHECK_FALSE(IsPart("PART REAL_GUITAR"));
    CHECK_FALSE(IsPart("PART DRUMS"));

    const auto chart = Scan(Midi({TrackBuilder("PART KEYS").Text(0, "[ENHANCED_OPENS]").Note(480, 600, 95),
                                  TrackBuilder("PART DRUMS").PhaseShift(0, 3, 1, true)}));
    REQUIRE(chart);
    CHECK_FALSE(chart->HasMarks());
}

TEST_CASE("open note pitches: one below each difficulty's green, none on easy") {
    CHECK(OpenPitchDifficulty(95) == 3);
    CHECK(OpenPitchDifficulty(83) == 2);
    CHECK(OpenPitchDifficulty(71) == 1);
    CHECK(OpenPitchDifficulty(59) == -1);
    CHECK(OpenPitchDifficulty(96) == -1);

    CHECK(GemPitchDifficulty(60) == 0);
    CHECK(GemPitchDifficulty(64) == 0);
    CHECK(GemPitchDifficulty(65) == -1);  // easy's force HOPO markers
    CHECK(GemPitchDifficulty(71) == 1);
    CHECK(GemPitchDifficulty(96) == 3);
    CHECK(GemPitchDifficulty(100) == 3);
    CHECK(GemPitchDifficulty(101) == -1);
    CHECK(GemPitchDifficulty(116) == -1);
}

TEST_CASE("open notes as MIDI notes need [ENHANCED_OPENS]") {
    const auto plain = Scan(Midi({TrackBuilder("PART BASS").Note(480, 600, 95)}));
    REQUIRE(plain);
    CHECK_FALSE(plain->HasMarks());
    const Track& bass = Find(*plain, "PART BASS");
    CHECK(Decide(bass, 3, 480, kGreen) == Gem{kGreen, 0});

    // the text can come after the notes, and without its brackets
    for (const char* text : {"[ENHANCED_OPENS]", "ENHANCED_OPENS", " [ENHANCED_OPENS] "}) {
        const auto chart = Scan(Midi({TrackBuilder("PART BASS")
                                          .Note(480, 600, 95)
                                          .Note(960, 1000, 83)
                                          .Note(1440, 1500, 71)
                                          .Text(2000, text)}));
        REQUIRE(chart);
        CHECK(chart->HasMarks());
        const Track& t = Find(*chart, "PART BASS");
        CHECK(t.enhanced_opens);
        CHECK(Decide(t, 3, 480, kGreen) == Gem{kGreen, kOpen});
        CHECK(Decide(t, 2, 960, kGreen) == Gem{kGreen, kOpen});
        CHECK(Decide(t, 1, 1440, kGreen) == Gem{kGreen, kOpen});
        // a difficulty's open is that difficulty's only
        CHECK(Decide(t, 2, 480, kGreen) == Gem{kGreen, 0});
        // a real green elsewhere stays green
        CHECK(Decide(t, 3, 720, kGreen) == Gem{kGreen, 0});
    }
}

TEST_CASE("an open note in a chord with fretted notes is left out of it") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR").Text(0, "[ENHANCED_OPENS]").Note(480, 600, 95)}));
    REQUIRE(chart);
    const Track& t = Find(*chart, "PART GUITAR");
    // the game's chord of green (the open, as PitchToSlot reads it) and red
    CHECK(Decide(t, 3, 480, kGreen | 0x2) == Gem{0x2, 0});
    // ComputeSlots' chords take notes up to 10 ticks apart
    CHECK(Decide(t, 3, 488, kGreen) == Gem{kGreen, kOpen});
    CHECK(Decide(t, 3, 472, kGreen) == Gem{kGreen, kOpen});
    CHECK(Decide(t, 3, 491, kGreen) == Gem{kGreen, 0});
}

TEST_CASE("Phase Shift's open sysex turns lone greens open, on its difficulty") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR")
                                      .PhaseShift(480, 3, kSysexOpen, true)
                                      .PhaseShift(960, 3, kSysexOpen, false)
                                      .PhaseShift(480, 0, kSysexOpen, true)
                                      .PhaseShift(960, 0, kSysexOpen, false)}));
    REQUIRE(chart);
    const Track& t = Find(*chart, "PART GUITAR");
    CHECK_FALSE(t.enhanced_opens);
    CHECK(t.open_ranges[3] == std::vector<Range>{{480, 960}});
    CHECK(Decide(t, 3, 480, kGreen) == Gem{kGreen, kOpen});
    CHECK(Decide(t, 3, 959, kGreen) == Gem{kGreen, kOpen});
    CHECK(Decide(t, 3, 960, kGreen) == Gem{kGreen, 0});
    CHECK(Decide(t, 3, 479, kGreen) == Gem{kGreen, 0});
    // only greens; a chord stays as written
    CHECK(Decide(t, 3, 600, 0x2) == Gem{0x2, 0});
    CHECK(Decide(t, 3, 600, kGreen | 0x4) == Gem{kGreen | 0x4, 0});
    // other difficulties aren't in it, and easy never has open notes
    CHECK(Decide(t, 2, 600, kGreen) == Gem{kGreen, 0});
    CHECK(Decide(t, 0, 600, kGreen) == Gem{kGreen, 0});
}

TEST_CASE("sysex for every difficulty, and spans left on") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR").PhaseShift(480, kSysexAllDifficulties, kSysexOpen, true)}));
    REQUIRE(chart);
    const Track& t = Find(*chart, "PART GUITAR");
    for (int d = 1; d < kDifficulties; d++) {
        CHECK(Decide(t, d, 100000, kGreen) == Gem{kGreen, kOpen});
    }
    CHECK(Decide(t, 0, 100000, kGreen) == Gem{kGreen, 0});
}

TEST_CASE("an off without an on, a repeated on, and an empty span change nothing") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR")
                                      .PhaseShift(100, 3, kSysexOpen, false)
                                      .PhaseShift(480, 3, kSysexOpen, true)
                                      .PhaseShift(600, 3, kSysexOpen, true)
                                      .PhaseShift(960, 3, kSysexOpen, false)
                                      .PhaseShift(2000, 2, kSysexOpen, true)
                                      .PhaseShift(2000, 2, kSysexOpen, false)}));
    REQUIRE(chart);
    const Track& t = Find(*chart, "PART GUITAR");
    CHECK(t.open_ranges[3] == std::vector<Range>{{480, 960}});
    CHECK(t.open_ranges[2].empty());
}

TEST_CASE("other sysex events are passed over") {
    // a different manufacturer's, a short one, an unknown type, a bad difficulty
    const std::string other = {char(0xF0), char(8), 0x43, 0x10, 0x00, 0x00, 0x03, 0x01, 0x01, char(0xF7)};
    const std::string shorter = {char(0xF0), char(4), 0x50, 0x53, 0x00, char(0xF7)};
    TrackBuilder t("PART GUITAR");
    t.Raw(0, other).Raw(0, shorter).PhaseShift(0, 3, 0x02, true).PhaseShift(0, 9, kSysexOpen, true);
    const auto chart = Scan(Midi({t}));
    REQUIRE(chart);
    CHECK_FALSE(chart->HasMarks());
}

TEST_CASE("taps: their sysex, or note 104 on every difficulty") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR")
                                      .PhaseShift(480, kSysexAllDifficulties, kSysexTap, true)
                                      .PhaseShift(960, kSysexAllDifficulties, kSysexTap, false),
                                  TrackBuilder("PART BASS").Note(1920, 2400, kTapNote)}));
    REQUIRE(chart);
    const Track& guitar = Find(*chart, "PART GUITAR");
    const Track& bass = Find(*chart, "PART BASS");
    for (int d = 0; d < kDifficulties; d++) {
        CHECK(Decide(guitar, d, 600, 0x4) == Gem{0x4, kTap});
        CHECK(Decide(guitar, d, 600, 0x6) == Gem{0x6, kTap});  // tap chords
        CHECK(Decide(guitar, d, 1000, 0x4) == Gem{0x4, 0});
        CHECK(Decide(bass, d, 1920, 0x1) == Gem{0x1, kTap});
        CHECK(Decide(bass, d, 2399, 0x10) == Gem{0x10, kTap});
        CHECK(Decide(bass, d, 2400, 0x10) == Gem{0x10, 0});
    }
}

TEST_CASE("an open note isn't a tap too") {
    const auto chart = Scan(Midi({TrackBuilder("PART GUITAR")
                                      .Text(0, "[ENHANCED_OPENS]")
                                      .Note(480, 600, 95)
                                      .PhaseShift(0, 3, kSysexTap, true)}));
    REQUIRE(chart);
    const Track& t = Find(*chart, "PART GUITAR");
    CHECK(Decide(t, 3, 480, kGreen) == Gem{kGreen, kOpen});
    CHECK(Decide(t, 3, 720, kGreen) == Gem{kGreen, kTap});
}

TEST_CASE("a Rock Band chart has no marks") {
    // the notes Rock Band 3 charts use on PART GUITAR: gems, force HOPO
    // markers, solo, overdrive and big rock ending lanes
    TrackBuilder t("PART GUITAR");
    t.Text(0, "[idle]");
    for (uint8_t p : {60, 64, 65, 66, 72, 84, 96, 100, 101, 102, 103, 116, 120, 124})
        t.Note(480, 600, p);
    const auto chart = Scan(Midi({TrackBuilder("EVENTS").Text(0, "[music_start]"), t}));
    REQUIRE(chart);
    CHECK(chart->tracks.size() == 2);
    CHECK(chart->tracks[0].name == "EVENTS");
    CHECK(chart->tracks[1].name == "PART GUITAR");
    CHECK_FALSE(chart->HasMarks());
    CHECK(Decide(chart->tracks[1], 3, 480, kGreen) == Gem{kGreen, 0});
}

TEST_CASE("a file that isn't MIDI, or is cut short") {
    CHECK_FALSE(Scan(""));
    CHECK_FALSE(Scan("RIFF0000"));
    std::string midi = Midi({TrackBuilder("PART GUITAR").Note(480, 600, 95)});
    CHECK(Scan(midi));
    midi.resize(midi.size() - 5);
    CHECK_FALSE(Scan(midi));
}

TEST_CASE("a gem's mark survives only with its magic") {
    CHECK(EncodeMark(0) == 0);
    CHECK(DecodeMark(EncodeMark(kOpen)) == kOpen);
    CHECK(DecodeMark(EncodeMark(kTap)) == kTap);
    CHECK(DecodeMark(EncodeMark(kOpen | kTap)) == (kOpen | kTap));
    CHECK(DecodeMark(EncodeMark(0x80)) == 0);
    // a Pro Guitar chord id, or anything else left in the word
    CHECK(DecodeMark(0) == 0);
    CHECK(DecodeMark(3) == 0);
    CHECK(DecodeMark(0xCDCDCDCD) == 0);
    CHECK(DecodeMark(kMarkMagic) == 0);
    CHECK(DecodeMark(kMarkMagic | 0x10) == 0);
}

TEST_CASE("HOPOs with an open note: it counts as a lane of its own") {
    constexpr int32_t kThreshold = 170;
    // green after open, open after green, both close enough
    CHECK(WillBeNoStrum(kGreen, kOpen, 0, kGreen, 0, 120, kThreshold));
    CHECK(WillBeNoStrum(kGreen, 0, 0, kGreen, kOpen, 120, kThreshold));
    // open after open, as the same fret twice, is strummed
    CHECK_FALSE(WillBeNoStrum(kGreen, kOpen, 0, kGreen, kOpen, 120, kThreshold));
    // open after red
    CHECK(WillBeNoStrum(0x2, 0, 0, kGreen, kOpen, 120, kThreshold));
    // too far apart
    CHECK_FALSE(WillBeNoStrum(0x2, 0, 0, kGreen, kOpen, 171, kThreshold));
    CHECK(WillBeNoStrum(0x2, 0, 0, kGreen, kOpen, 170, kThreshold));
    // a chord after an open isn't a HOPO, as after any note
    CHECK_FALSE(WillBeNoStrum(kGreen, kOpen, 0, 0x6, 0, 120, kThreshold));
    // and without opens it's the game's rule
    CHECK(WillBeNoStrum(0x2, 0, 0, 0x4, 0, 120, kThreshold));
    CHECK_FALSE(WillBeNoStrum(0x2, 0, 0, 0x2, 0, 120, kThreshold));
    CHECK_FALSE(WillBeNoStrum(0x6, 0, 0, 0x2, 0, 120, kThreshold));
}

TEST_CASE("an open note wants no frets held") {
    CHECK(OpenFretMatch(0));
    CHECK_FALSE(OpenFretMatch(1));
    CHECK_FALSE(OpenFretMatch(0x10));
}
