#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "src/Net/lyrics.h"

// What the music visualizer (visualizer.h) knows of a song from its chart,
// the MIDI file the game plays it from: its beats and bars (the BEAT track,
// or the tempo map's quarter notes), its practice sections (the EVENTS
// track's [prc_...] or [section ...]), each part's notes on Expert, and its
// lead vocals' lines. All in the song's seconds, so a frame looks them up at
// the song's clock and is in time through pauses, practice and song speed.
// Nothing here needs the game.

namespace band3::visualizer {

// the parts a visualizer follows, left to right as the band stands
enum Part : int { kGuitar, kBass, kDrums, kVocals, kKeys, kBacking, kPartCount };

struct Section {
    double start = 0;
    std::string name;  // "verse 1", "chorus", "guitar solo"
};

struct SongChart {
    std::vector<double> beats;  // each beat's start, the bars' first beats too
    std::vector<double> bars;   // each bar's first beat
    std::vector<Section> sections;
    // each part's note starts on Expert (a chord is one), in order; the
    // backing track has none
    std::array<std::vector<double>, kPartCount> notes;
    std::vector<double> kicks, snares, cymbals;  // the drums' Expert notes by pad
    std::vector<lyrics::Line> lines;             // lead vocals', in ms as lyrics.h has them
    double end = 0;                              // its last event
};

// a chart read from a song's MIDI file; empty lists for what it doesn't have
SongChart ChartFromMidi(const lyrics::MidiFile& midi);

// "[prc_verse_1a]" or "[section verse_1]" as a section's name ("verse 1a");
// empty for any other text
std::string SectionName(std::string_view text);

// Where `t` is in the song's beats: the beat it's in and how far into it
// (0..1), the same for its bar, and the beat's length. Before the first beat
// and past the last, beats go on at the nearest one's length (120 bpm without
// any).
struct BeatClock {
    int64_t beat = 0;
    double beat_phase = 0;
    int64_t bar = 0;
    double bar_phase = 0;
    double beat_length = 0.5;
};
BeatClock BeatAt(const SongChart& chart, double t);

// seconds since the last of `times` at or before t; a large number for none
double SinceLast(const std::vector<double>& times, double t);
// how many of `times` are in [from, to)
size_t CountIn(const std::vector<double>& times, double from, double to);

// the section t is in, -1 before the first
int SectionAt(const SongChart& chart, double t);

// the lead vocal line being sung at t, or the next one if it starts within
// `lead` seconds; null for none
const lyrics::Line* LineAt(const SongChart& chart, double t, double lead = 1.0);

}
