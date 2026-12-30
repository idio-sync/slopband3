#include "src/Audio/mix_low_pass.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <numbers>

#include "src/Audio/mix_recorder.h"

namespace band3::audio {

void MixLowPass::Process(uint8_t* big_endian_planes, bool on) {
    // the whole glide takes about this long, even to the ear: so many octaves a second
    constexpr double kGlideSeconds = 0.7;
    const bool starting = cutoff_ >= kOpenHz;
    if (!on && starting) return;
    const double glide = std::pow(kOpenHz / kLowPassHz, double(kMixBlockFrames) / kMixRate / kGlideSeconds);
    cutoff_ = on ? std::max(kLowPassHz, cutoff_ / glide) : std::min(kOpenHz, cutoff_ * glide);

    // a Butterworth low-pass as a state-variable filter (Andrew Simper's), whose
    // memory stays right as the cutoff moves: a biquad's clicks near the top
    const double g = std::tan(std::numbers::pi * cutoff_ / kMixRate);
    const double a1 = 1.0 / (1.0 + g * (g + std::numbers::sqrt2)), a2 = g * a1, a3 = g * a2;
    for (int plane = 0; plane < kPlanes; plane++) {
        Memory m = memory_[size_t(plane)];
        uint8_t* at = big_endian_planes + size_t(plane) * kMixBlockFrames * 4;
        for (size_t i = 0; i < kMixBlockFrames; i++, at += 4) {
            uint32_t bits;
            std::memcpy(&bits, at, 4);
            double in = std::bit_cast<float>(std::byteswap(bits));
            // one bad sample would stay in the filter for good
            if (!std::isfinite(in)) in = 0.0;
            // as if the first sample had been going on all along: from silence
            // the first ones out would fall short of it, a click
            if (starting && i == 0) m = {0.0, in};
            const double rest = in - m.b;
            const double band = a1 * m.a + a2 * rest;
            const double out = m.b + a2 * m.a + a3 * rest;
            m.a = 2.0 * band - m.a;
            m.b = 2.0 * out - m.b;
            bits = std::byteswap(std::bit_cast<uint32_t>(float(out)));
            std::memcpy(at, &bits, 4);
        }
        memory_[size_t(plane)] = m;
    }
}

}  // namespace band3::audio
