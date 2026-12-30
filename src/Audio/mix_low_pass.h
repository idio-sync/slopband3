#pragma once
#include <array>
#include <cstdint>

namespace band3::audio {

// Muffles the game's final mix, a block at a time: a 12 dB an octave low-pass
// whose cutoff glides from out of hearing down to kLowPassHz as it's switched
// on, and back up as it's switched off, so neither is heard as a jump.
class MixLowPass {
public:
    static constexpr double kLowPassHz = 800.0;

    // One block as XAudio's hook has it (mix_recorder.h): kPlanes planes of
    // kMixBlockFrames big-endian floats, changed in place. Left alone when it's
    // off and the glide back is over.
    void Process(uint8_t* big_endian_planes, bool on);

private:
    static constexpr int kPlanes = 6;
    static constexpr double kOpenHz = 20000.0;

    double cutoff_ = kOpenHz;
    struct Memory {
        double a = 0, b = 0;
    };
    std::array<Memory, kPlanes> memory_{};
};

}  // namespace band3::audio
