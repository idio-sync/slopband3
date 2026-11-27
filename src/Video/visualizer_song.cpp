#include "src/Video/visualizer_song.h"

#include <algorithm>
#include <cmath>

namespace band3::visualizer {

namespace {

// the BEAT track's notes: a bar's first beat, and the others
constexpr uint8_t kDownbeat = 12;
constexpr uint8_t kBeat = 13;
// Expert's five lanes on the five-lane tracks (and the drums' pads)
constexpr uint8_t kExpertLow = 96;
constexpr uint8_t kExpertHigh = 100;
// the vocals' pitched notes
constexpr uint8_t kVocalLow = 36;
constexpr uint8_t kVocalHigh = 84;
// notes this close are one chord
constexpr double kChordSeconds = 0.012;

const lyrics::MidiTrack* Track(const lyrics::MidiFile& midi, std::string_view name) {
    for (const lyrics::MidiTrack& track : midi.tracks) {
        if (track.name == name) return &track;
    }
    return nullptr;
}

// the starts of a track's notes from low to high, chords as one
std::vector<double> NoteStarts(const lyrics::MidiTrack* track, const lyrics::TempoMap& tempo,
                               uint8_t low, uint8_t high) {
    std::vector<double> out;
    if (!track) return out;
    for (const lyrics::MidiEvent& e : track->events) {
        if (e.kind != lyrics::MidiEvent::Kind::kNoteOn || e.note < low || e.note > high) continue;
        const double t = tempo.Ms(e.tick) / 1000.0;
        if (!out.empty() && t - out.back() < kChordSeconds) continue;
        out.push_back(t);
    }
    std::sort(out.begin(), out.end());
    return out;
}

uint32_t LastTick(const lyrics::MidiFile& midi) {
    uint32_t last = 0;
    for (const lyrics::MidiTrack& track : midi.tracks) {
        if (!track.events.empty()) last = std::max(last, track.events.back().tick);
    }
    return last;
}

// a time on a beat, to rounding, counts as that beat's
constexpr double kOnBeat = 1e-6;
double Floor(double v) { return std::floor(v + kOnBeat); }

// the beat length at the n-th gap of `times`, from the nearest two
double GapAt(const std::vector<double>& times, size_t i) {
    if (times.size() < 2) return 0.5;
    i = std::min(i, times.size() - 2);
    const double gap = times[i + 1] - times[i];
    return gap > 0.01 ? gap : 0.5;
}

}

std::string SectionName(std::string_view text) {
    // trimmed, and without its brackets
    while (!text.empty() && (text.front() == ' ' || text.front() == '[')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == ']')) text.remove_suffix(1);
    std::string_view name;
    if (text.starts_with("prc_")) {
        name = text.substr(4);
    } else if (text.starts_with("section ")) {
        name = text.substr(8);
    } else {
        return {};
    }
    std::string out(name);
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

SongChart ChartFromMidi(const lyrics::MidiFile& midi) {
    SongChart chart;
    if (midi.ticks_per_quarter == 0) return chart;
    const lyrics::TempoMap tempo(midi);
    const uint32_t last = LastTick(midi);
    chart.end = tempo.Ms(last) / 1000.0;

    // the beats: the BEAT track's, or every quarter note with a bar every four
    if (const lyrics::MidiTrack* beat = Track(midi, "BEAT")) {
        for (const lyrics::MidiEvent& e : beat->events) {
            if (e.kind != lyrics::MidiEvent::Kind::kNoteOn) continue;
            if (e.note != kDownbeat && e.note != kBeat) continue;
            const double t = tempo.Ms(e.tick) / 1000.0;
            if (!chart.beats.empty() && t - chart.beats.back() < kChordSeconds) continue;
            chart.beats.push_back(t);
            if (e.note == kDownbeat) chart.bars.push_back(t);
        }
    }
    if (chart.beats.size() < 2) {
        chart.beats.clear();
        chart.bars.clear();
        for (uint32_t tick = 0, n = 0; tick <= last; tick += midi.ticks_per_quarter, n++) {
            const double t = tempo.Ms(tick) / 1000.0;
            chart.beats.push_back(t);
            if (n % 4 == 0) chart.bars.push_back(t);
        }
    }
    if (chart.bars.empty() && !chart.beats.empty()) {
        for (size_t i = 0; i < chart.beats.size(); i += 4) chart.bars.push_back(chart.beats[i]);
    }

    if (const lyrics::MidiTrack* events = Track(midi, "EVENTS")) {
        for (const lyrics::MidiEvent& e : events->events) {
            if (e.kind != lyrics::MidiEvent::Kind::kText) continue;
            std::string name = SectionName(e.text);
            if (!name.empty()) chart.sections.push_back({tempo.Ms(e.tick) / 1000.0, std::move(name)});
        }
        std::stable_sort(chart.sections.begin(), chart.sections.end(),
                         [](const Section& a, const Section& b) { return a.start < b.start; });
    }

    chart.notes[kGuitar] = NoteStarts(Track(midi, "PART GUITAR"), tempo, kExpertLow, kExpertHigh);
    chart.notes[kBass] = NoteStarts(Track(midi, "PART BASS"), tempo, kExpertLow, kExpertHigh);
    chart.notes[kKeys] = NoteStarts(Track(midi, "PART KEYS"), tempo, kExpertLow, kExpertHigh);
    const lyrics::MidiTrack* drums = Track(midi, "PART DRUMS");
    chart.notes[kDrums] = NoteStarts(drums, tempo, kExpertLow, kExpertHigh);
    chart.kicks = NoteStarts(drums, tempo, kExpertLow, kExpertLow);
    chart.snares = NoteStarts(drums, tempo, kExpertLow + 1, kExpertLow + 1);
    chart.cymbals = NoteStarts(drums, tempo, kExpertLow + 2, kExpertHigh);
    const lyrics::MidiTrack* vocals = Track(midi, "PART VOCALS");
    if (!vocals) vocals = Track(midi, "HARM1");
    chart.notes[kVocals] = NoteStarts(vocals, tempo, kVocalLow, kVocalHigh);

    // the lead's lines, else the first harmony's
    const std::vector<lyrics::Part> parts = lyrics::FromMidi(midi);
    if (!parts.empty()) chart.lines = parts.front().lines;
    return chart;
}

BeatClock BeatAt(const SongChart& chart, double t) {
    BeatClock c;
    const std::vector<double>& beats = chart.beats;
    if (beats.empty()) {
        c.beat_length = 0.5;
        const double b = t / c.beat_length;
        c.beat = int64_t(Floor(b));
        c.beat_phase = b - Floor(b);
        c.bar = int64_t(Floor(b / 4));
        c.bar_phase = b / 4 - Floor(b / 4);
        return c;
    }
    // the beat t is in, going on at the nearest beat's length outside them
    const auto after = std::upper_bound(beats.begin(), beats.end(), t);
    if (after == beats.begin()) {
        c.beat_length = GapAt(beats, 0);
        const double b = (t - beats.front()) / c.beat_length;
        c.beat = int64_t(Floor(b));
        c.beat_phase = b - Floor(b);
    } else {
        const size_t i = size_t(after - beats.begin()) - 1;
        c.beat_length = GapAt(beats, i);
        const double into = (t - beats[i]) / c.beat_length;
        const double whole = Floor(into);
        c.beat = int64_t(i) + int64_t(whole);
        c.beat_phase = into - whole;
    }
    // the bar, likewise; a bar is four beats where there are none
    const std::vector<double>& bars = chart.bars;
    if (bars.size() < 2) {
        const double b = (double(c.beat) + c.beat_phase) / 4;
        c.bar = int64_t(Floor(b));
        c.bar_phase = b - Floor(b);
        return c;
    }
    const auto bar_after = std::upper_bound(bars.begin(), bars.end(), t);
    if (bar_after == bars.begin()) {
        const double len = GapAt(bars, 0);
        const double b = (t - bars.front()) / len;
        c.bar = int64_t(Floor(b));
        c.bar_phase = b - Floor(b);
    } else {
        const size_t i = size_t(bar_after - bars.begin()) - 1;
        const double len = GapAt(bars, i);
        const double into = (t - bars[i]) / len;
        const double whole = Floor(into);
        c.bar = int64_t(i) + int64_t(whole);
        c.bar_phase = into - whole;
    }
    return c;
}

double SinceLast(const std::vector<double>& times, double t) {
    const auto after = std::upper_bound(times.begin(), times.end(), t);
    if (after == times.begin()) return 1e9;
    return t - *(after - 1);
}

size_t CountIn(const std::vector<double>& times, double from, double to) {
    if (to <= from) return 0;
    const auto a = std::lower_bound(times.begin(), times.end(), from);
    const auto b = std::lower_bound(a, times.end(), to);
    return size_t(b - a);
}

int SectionAt(const SongChart& chart, double t) {
    const auto after = std::upper_bound(chart.sections.begin(), chart.sections.end(), t,
                                        [](double v, const Section& s) { return v < s.start; });
    return int(after - chart.sections.begin()) - 1;
}

const lyrics::Line* LineAt(const SongChart& chart, double t, double lead) {
    const double ms = t * 1000.0;
    for (const lyrics::Line& line : chart.lines) {
        if (ms < line.start_ms - lead * 1000.0) return nullptr;
        if (ms < line.end_ms) return &line;
    }
    return nullptr;
}

}
