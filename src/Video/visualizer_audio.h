#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "src/Content/song_dta.h"
#include "src/Video/video_decoder.h"
#include "src/Video/visualizer_song.h"

// How loud each of a song's parts is through it, for the music visualizer
// (visualizer.h): Rock Band's audio keeps each part on channels of its own
// (songs.dta's (tracks ...)), so the drums, bass, guitar, keys, vocals and
// backing are heard apart without separating them. Read before the song
// plays, a hundred times a second, with the whole mix's lows, mids and highs.
// Each is scaled to its own loudest stretch, so a quiet part still moves.
// Nothing here needs the game.

namespace band3::visualizer {

// the mix's three bands: under about 150 Hz, to about 2.5 kHz, and above
enum Band : int { kLow, kMid, kHigh, kBandCount };

// which of the audio's channels are each part's
struct StemMap {
    std::array<std::vector<int>, kPartCount> channels;
    std::vector<int> crowd;  // left out of everything
};

// From the song's tracks: drum, bass, guitar, keys and vocals by name, and the
// backing track every channel no part or the crowd has. Without tracks (the
// game's own songs), all of it is the backing track's.
StemMap StemsFor(const std::optional<content::DtaTracks>& tracks, int channels);

struct AudioFrame {
    std::array<float, kPartCount> level{};  // 0..1
    std::array<float, kBandCount> band{};   // 0..1
};

struct AudioFeatures {
    static constexpr double kRate = 100.0;  // frames a second
    // 0..255 each, a frame every 1 / kRate seconds from the song's start
    std::vector<std::array<uint8_t, kPartCount>> levels;
    std::vector<std::array<uint8_t, kBandCount>> bands;
    // which parts have any sound at all
    std::array<bool, kPartCount> present{};

    bool empty() const { return levels.empty(); }
    // at `t` seconds, between the two nearest frames; silence outside them
    AudioFrame At(double t) const;
};

// The mix as it plays, for a song whose audio couldn't be read ahead (an
// encrypted one band3 can't decrypt): its lows, mids and highs, each scaled
// to its loudest of late (that falls a decibel a second), so it moves at any
// volume. Fed a block at a time from the audio thread; read from another.
class LiveBands {
public:
    void Add(const float* mono, size_t frames, int rate);
    AudioFrame Levels() const;

private:
    double low_ = 0, mid_low_ = 0;
    std::array<float, kBandCount> level_{};
    std::array<float, kBandCount> top_db_{-60.0f, -60.0f, -60.0f};
    std::array<float, kBandCount> shown_{};
};

class FeatureBuilder {
public:
    explicit FeatureBuilder(StemMap stems) : stems_(std::move(stems)) {}
    // the next block of the song's audio, every channel apart
    void Add(const video::AudioBlock& block);
    // what was added, each part and band scaled to its loudest
    AudioFeatures Finish();

private:
    void EndFrame();

    StemMap stems_;
    int rate_ = 0;
    int hop_ = 0;           // samples a frame
    int in_frame_ = 0;      // samples in the frame so far
    std::vector<int> part_of_;  // each channel's part, -1 for the crowd
    std::array<double, kPartCount> sums_{};
    std::array<double, kBandCount> band_sums_{};
    std::array<int, kPartCount> counts_{};  // channels a part has
    double low_ = 0, mid_low_ = 0;          // the band filters' state
    double low_k_ = 0, mid_k_ = 0;
    std::vector<std::array<float, kPartCount>> rms_;
    std::vector<std::array<float, kBandCount>> band_rms_;
};

}
