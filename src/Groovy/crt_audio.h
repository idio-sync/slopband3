#pragma once

// The game's sound for the MiSTer (groovy_audio.cpp takes it from
// XAudioSubmitRenderDriverFrame): each 256-frame block of the final 5.1 mix
// folded to stereo as the SDK folds it for a stereo device (audio/downmix.h's
// StereoFold), then sent a field's worth at a time as s16le at 48 kHz.
//
// The PC's sound device paces the game's mix and the MiSTer plays on its own
// clock, so the two drift apart (a few hundred ppm). CrtAudio keeps a little
// of the mix and resamples what it sends by a ratio within kMaxDrift, steered
// by how full it is, so it neither runs dry nor grows; the PC's device stays
// the game's clock. No threads here (the caller locks); unit-tested.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace band3::groovy {

inline constexpr int kMixFrames = 256;    // a block of the game's mix
inline constexpr int kMixChannels = 6;    // FL FR C LFE BL BR
inline constexpr int kAudioRate = 48000;

// StereoFold's weights (the front channels weigh 1)
struct Fold {
    float center = 0.70710678f, surround = 0.70710678f, lfe = 0, scale = 0.58578644f;
};

// One block as the guest hands it over: kMixChannels planes of kMixFrames
// big-endian floats. Appends kMixFrames stereo frames (L R) to `out`.
void FoldBlock(const uint8_t* planar_be, const Fold& fold, std::vector<float>& out);

class CrtAudio {
 public:
    // the fill CrtAudio steers to, and past which it lets the oldest go
    // (a stall: the MiSTer stopped asking), in frames
    static constexpr double kTarget = 1600;  // two fields
    static constexpr size_t kMost = 9600;    // 200 ms
    // the furthest the resampling ratio moves from 1
    static constexpr double kMaxDrift = 0.002;
    // fill error (frames) that moves it all the way
    static constexpr double kFullSwing = 1200;

    // stereo frames (L R floats)
    void Push(const float* stereo, size_t frames);
    // a field's sound: `frames` stereo frames as s16le (4 bytes each) into
    // `out`, resampled from what's kept by the current ratio; what's
    // missing (nothing pushed lately) is silence and counted
    void Take(size_t frames, std::vector<uint8_t>& out);
    // forgets what's kept (a new session)
    void Reset();

    size_t Kept() const { return kept_.size() / 2; }
    double Ratio() const { return ratio_; }
    uint64_t Underruns() const { return underruns_; }
    uint64_t Dropped() const { return dropped_; }

 private:
    std::vector<float> kept_;  // stereo frames not yet sent
    double pos_ = 0;           // where in kept_'s first frames the next sample is
    double ratio_ = 1;
    double fill_avg_ = kTarget;
    uint64_t underruns_ = 0, dropped_ = 0;
};

// Frames each field carries at `field_rate` fields a second, exactly: the
// fraction carried over (`carry` kept by the caller between fields, 0 at the
// start), so 59.94 fields take 800 or 801 frames for 48 kHz
size_t FieldFrames(double field_rate, double& carry);

}  // namespace band3::groovy
