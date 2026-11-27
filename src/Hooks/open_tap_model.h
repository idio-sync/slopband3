#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Open notes and tap notes on PART GUITAR and PART BASS, apart from the hooks
// (src/Hooks/open_tap_notes.cpp) so it can be tested: reading them out of a
// song's MIDI file, deciding which of the game's gems they make open or tap,
// and the HOPO rule with an open note in it. Nothing here needs the game.
//
// How charts author them, as Clone Hero, YARG and Guitar Hero read them:
// - open notes as notes of their own, one below each difficulty's green: 95
//   expert, 83 hard, 71 medium (none on easy). Only on a track with an
//   [ENHANCED_OPENS] text event.
// - or Phase Shift's sysex: F0 08 50 53 00 00 <difficulty> 01 <1 on, 0 off> F7.
//   Every lone green note from on to off is open. Difficulty 0 easy .. 3
//   expert, FF all of them.
// - taps the same way, with type 04 in place of 01; or note 104, every note
//   it spans on every difficulty.
//
// In the game an open note stays a green gem, so every part of the game that
// needs a lane keeps working, with a mark the hooks read (EncodeMark).

namespace band3::open_tap {

constexpr int kDifficulties = 4;  // easy, medium, hard, expert
constexpr int kExpert = 3;
constexpr uint32_t kNoEnd = UINT32_MAX;

// a gem's marks
constexpr uint8_t kOpen = 1;
constexpr uint8_t kTap = 2;

// SongParser::ComputeSlots makes one chord of notes starting this close
constexpr uint32_t kChordTicks = 10;

constexpr int kTapNote = 104;
constexpr uint8_t kSysexOpen = 0x01;
constexpr uint8_t kSysexTap = 0x04;
constexpr uint8_t kSysexAllDifficulties = 0xFF;

constexpr uint32_t kGreen = 1;
constexpr uint32_t kFiveLanes = 0x1F;

// the two tracks open and tap notes are read on
inline bool IsPart(std::string_view name) {
    return name == "PART GUITAR" || name == "PART BASS";
}

// the difficulty an open note's pitch is for, or -1
inline int OpenPitchDifficulty(int pitch) {
    switch (pitch) {
    case 71: return 1;
    case 83: return 2;
    case 95: return 3;
    default: return -1;
    }
}

// the difficulty a five-lane gem's pitch is for (60-64 easy .. 96-100
// expert, as SongParser::PitchToSlot reads them, and the open notes), or -1
inline int GemPitchDifficulty(int pitch) {
    if (const int open = OpenPitchDifficulty(pitch); open >= 0) return open;
    if (pitch < 60 || pitch > 100) return -1;
    const int lane = (pitch - 60) % 12;
    return lane < 5 ? (pitch - 60) / 12 : -1;
}

// ticks from start up to (not including) end
struct Range {
    uint32_t start = 0;
    uint32_t end = kNoEnd;

    bool operator==(const Range&) const = default;
};

inline bool InRanges(const std::vector<Range>& ranges, uint32_t tick) {
    for (const Range& r : ranges) {
        if (r.start <= tick && tick < r.end) return true;
        if (r.start > tick) break;
    }
    return false;
}

// What one MIDI track has. Only PART GUITAR's and PART BASS's are read past
// their name.
struct Track {
    std::string name;
    bool enhanced_opens = false;
    // by difficulty: the ticks open notes start at (easy's always empty)
    std::array<std::vector<uint32_t>, kDifficulties> open_notes;
    // by difficulty: the open and tap sysex spans, and note 104's
    std::array<std::vector<Range>, kDifficulties> open_ranges;
    std::array<std::vector<Range>, kDifficulties> tap_ranges;

    // anything that would change a gem
    bool HasMarks() const {
        for (int d = 0; d < kDifficulties; d++) {
            if (enhanced_opens && !open_notes[d].empty()) return true;
            if (!open_ranges[d].empty() || !tap_ranges[d].empty()) return true;
        }
        return false;
    }
};

// a song's MIDI file's tracks, in the order of its MTrk chunks, as
// MidiReader counts them (SongParser::OnNewTrack's index)
struct Chart {
    std::vector<Track> tracks;

    bool HasMarks() const {
        return std::any_of(tracks.begin(), tracks.end(),
                           [](const Track& t) { return t.HasMarks(); });
    }
};

namespace detail {

// big-endian numbers and variable-length quantities; once anything runs past
// the end, ok stays false and every read gives 0
struct Reader {
    std::string_view data;
    size_t pos = 0;
    bool ok = true;

    uint8_t U8() {
        if (!ok || pos >= data.size()) {
            ok = false;
            return 0;
        }
        return static_cast<uint8_t>(data[pos++]);
    }
    uint32_t Be(int bytes) {
        uint32_t v = 0;
        for (int i = 0; i < bytes; i++) v = (v << 8) | U8();
        return v;
    }
    uint32_t Vlq() {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) {
            const uint8_t b = U8();
            v = (v << 7) | (b & 0x7F);
            if (!(b & 0x80)) return v;
        }
        ok = false;
        return 0;
    }
    std::string_view Take(size_t n) {
        if (!ok || data.size() - pos < n) {
            ok = false;
            return {};
        }
        const std::string_view out = data.substr(pos, n);
        pos += n;
        return out;
    }
};

inline std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

inline void Open(std::vector<Range>& ranges, uint32_t tick) {
    if (!ranges.empty() && ranges.back().end == kNoEnd) return;  // already on
    ranges.push_back(Range{tick, kNoEnd});
}

inline void Close(std::vector<Range>& ranges, uint32_t tick) {
    if (ranges.empty() || ranges.back().end != kNoEnd) return;  // not on
    if (ranges.back().start >= tick) {
        ranges.pop_back();  // spans nothing
        return;
    }
    ranges.back().end = tick;
}

// Phase Shift's sysex body (after F0 and its length): 50 53 00 00 <difficulty>
// <type> <on/off>, its F7 included or not
inline void Sysex(Track& track, uint32_t tick, std::string_view body) {
    if (body.size() < 7) return;
    auto at = [&](size_t i) { return static_cast<uint8_t>(body[i]); };
    if (at(0) != 0x50 || at(1) != 0x53 || at(2) != 0x00 || at(3) != 0x00) return;
    const uint8_t difficulty = at(4);
    const uint8_t type = at(5);
    const bool on = at(6) != 0;
    if (type != kSysexOpen && type != kSysexTap) return;
    if (difficulty >= kDifficulties && difficulty != kSysexAllDifficulties) return;
    for (int d = 0; d < kDifficulties; d++) {
        if (difficulty != kSysexAllDifficulties && d != difficulty) continue;
        auto& ranges = type == kSysexOpen ? track.open_ranges[d] : track.tap_ranges[d];
        if (on)
            Open(ranges, tick);
        else
            Close(ranges, tick);
    }
}

inline std::optional<Track> ReadTrack(std::string_view bytes) {
    Reader r{bytes};
    Track track;
    bool named = false;
    bool part = false;
    uint32_t tick = 0;
    uint8_t status = 0;  // running status; meta events and sysex end it
    while (r.ok && r.pos < bytes.size()) {
        tick += r.Vlq();
        const uint8_t b = r.U8();
        if (b == 0xFF) {
            const uint8_t type = r.U8();
            const std::string_view body = r.Take(r.Vlq());
            status = 0;
            if (!r.ok) break;
            if (type == 0x2F) break;  // end of track
            if (type == 0x03 && !named) {
                track.name = std::string(body);
                named = true;
                part = IsPart(track.name);
            } else if (part && type == 0x01) {
                const std::string_view text = Trim(body);
                if (text == "[ENHANCED_OPENS]" || text == "ENHANCED_OPENS")
                    track.enhanced_opens = true;
            }
            continue;
        }
        if (b == 0xF0 || b == 0xF7) {
            const std::string_view body = r.Take(r.Vlq());
            status = 0;
            if (part && r.ok) Sysex(track, tick, body);
            continue;
        }
        if (b > 0xF0) return std::nullopt;  // system messages don't belong in a file
        uint8_t first;
        if (b & 0x80) {
            status = b;
            first = r.U8();
        } else {
            if (!status) return std::nullopt;
            first = b;
        }
        const uint8_t kind = status & 0xF0;
        const uint8_t second = (kind == 0xC0 || kind == 0xD0) ? 0 : r.U8();
        if (!r.ok) break;
        if (!part || (kind != 0x90 && kind != 0x80)) continue;
        const bool on = kind == 0x90 && second > 0;
        if (first == kTapNote) {
            for (auto& ranges : track.tap_ranges) {
                if (on)
                    Open(ranges, tick);
                else
                    Close(ranges, tick);
            }
        } else if (const int d = OpenPitchDifficulty(first); d >= 0 && on) {
            track.open_notes[d].push_back(tick);
        }
    }
    if (!r.ok) return std::nullopt;
    return track;
}

}  // namespace detail

// nullopt when it isn't a standard MIDI file, or a chunk or event runs past
// its end
inline std::optional<Chart> Scan(std::string_view bytes) {
    detail::Reader r{bytes};
    if (r.Take(4) != "MThd") return std::nullopt;
    const uint32_t header_size = r.Be(4);
    if (!r.ok || header_size < 6) return std::nullopt;
    r.Be(2);  // format
    const uint32_t count = r.Be(2);
    r.Be(2);  // division
    r.Take(header_size - 6);
    if (!r.ok) return std::nullopt;
    Chart chart;
    while (chart.tracks.size() < count && r.pos < bytes.size()) {
        const std::string_view id = r.Take(4);
        const std::string_view body = r.Take(r.Be(4));
        if (!r.ok) return std::nullopt;
        if (id != "MTrk") continue;  // MidiReader counts only MTrk chunks
        std::optional<Track> track = detail::ReadTrack(body);
        if (!track) return std::nullopt;
        chart.tracks.push_back(std::move(*track));
    }
    return chart;
}

// What a gem the game made on `track` at `difficulty` becomes: its lanes and
// its marks. `tick` is where it starts, `slots` its lanes (bit 0 green). An
// open note's gem is green (PitchToSlot reads its pitch as green's); one in a
// chord with fretted notes is left out of the chord, as there's no strumming
// an open and frets at once. Easy has no open notes.
struct Gem {
    uint32_t slots = 0;
    uint8_t marks = 0;

    bool operator==(const Gem&) const = default;
};

inline bool NearAny(const std::vector<uint32_t>& ticks, uint32_t tick) {
    const uint32_t from = tick > kChordTicks ? tick - kChordTicks : 0;
    const auto it = std::lower_bound(ticks.begin(), ticks.end(), from);
    return it != ticks.end() && *it <= tick + kChordTicks;
}

inline Gem Decide(const Track& track, int difficulty, uint32_t tick, uint32_t slots) {
    Gem gem{slots, 0};
    if (difficulty < 0 || difficulty >= kDifficulties || !slots) return gem;
    const bool has_opens = difficulty > 0;
    if (has_opens && track.enhanced_opens && NearAny(track.open_notes[difficulty], tick)) {
        if (slots == kGreen)
            gem.marks = kOpen;
        else
            gem.slots = slots & ~kGreen;
    } else if (has_opens && slots == kGreen && InRanges(track.open_ranges[difficulty], tick)) {
        gem.marks = kOpen;
    }
    // an open note isn't also a tap: it's hit with no frets
    if (!(gem.marks & kOpen) && InRanges(track.tap_ranges[difficulty], tick)) gem.marks |= kTap;
    return gem;
}

// The mark as a gem keeps it: in GameGem's mRGChordID (+0x38), which only
// Pro Guitar gems use and which operator= and CopyGem copy. A five-lane gem's
// is never set by the game, so a gem only counts as marked with the magic
// above its two bits.
constexpr uint32_t kMarkMagic = 0x4F505400;  // "OPT"

inline uint32_t EncodeMark(uint8_t marks) {
    return marks & (kOpen | kTap) ? kMarkMagic | (marks & (kOpen | kTap)) : 0;
}

inline uint8_t DecodeMark(uint32_t word) {
    if ((word & ~uint32_t(kOpen | kTap)) != kMarkMagic) return 0;
    return static_cast<uint8_t>(word & (kOpen | kTap));
}

// GameGemList::WillBeNoStrum for five-lane gems with an open note on either
// side: a gem is a HOPO when it's a single note, close enough to the one
// before (`threshold` ticks) and not the same note. An open note counts as a
// lane of its own, so open after green, or green after open, is a HOPO.
inline bool WillBeNoStrum(uint32_t prev_slots, uint8_t prev_marks, uint32_t prev_tick,
                          uint32_t slots, uint8_t marks, uint32_t tick, int32_t threshold) {
    if (static_cast<int64_t>(tick) - static_cast<int64_t>(prev_tick) > threshold) return false;
    constexpr uint32_t kOpenLane = 1u << 5;
    const uint32_t lanes = marks & kOpen ? kOpenLane : slots;
    const uint32_t prev_lanes = prev_marks & kOpen ? kOpenLane : prev_slots;
    return !(lanes & prev_lanes) && std::popcount(lanes) == 1;
}

// What the hit rules make of the frets held (a bit per fret, green first)
// for an open note: it wants none.
inline bool OpenFretMatch(uint32_t frets_down) { return (frets_down & kFiveLanes) == 0; }

}  // namespace band3::open_tap
