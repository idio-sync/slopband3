// Checks the queue screen's muffling (src/Audio/mix_low_pass.cpp): what it
// keeps, what it takes out, and that switching it leaves no jump.

#include <doctest/doctest.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <vector>
#include "src/Audio/mix_low_pass.h"
#include "src/Audio/mix_recorder.h"

using namespace band3::audio;

namespace {

constexpr size_t kPlanes = 6;

// a tone on every plane, a block at a time
struct Tone {
    double hz;
    size_t frame = 0;

    std::vector<uint8_t> Block() {
        std::vector<uint8_t> out(kPlanes * kMixBlockFrames * 4);
        for (size_t p = 0; p < kPlanes; p++) {
            for (size_t i = 0; i < kMixBlockFrames; i++) {
                const double t = double(frame + i) / kMixRate;
                Put(out, p, i, float(0.5 * std::sin(2.0 * std::numbers::pi * hz * t)));
            }
        }
        frame += kMixBlockFrames;
        return out;
    }
    static void Put(std::vector<uint8_t>& block, size_t plane, size_t i, float sample) {
        const uint32_t bits = std::byteswap(std::bit_cast<uint32_t>(sample));
        std::memcpy(block.data() + (plane * kMixBlockFrames + i) * 4, &bits, 4);
    }
    static float At(const std::vector<uint8_t>& block, size_t plane, size_t i) {
        uint32_t bits;
        std::memcpy(&bits, block.data() + (plane * kMixBlockFrames + i) * 4, 4);
        return std::bit_cast<float>(std::byteswap(bits));
    }
};

constexpr int kSecond = kMixRate / int(kMixBlockFrames);

// the tone's loudest on a plane, once the filter has been on for a second
float PeakWhenOn(double hz, size_t plane) {
    MixLowPass filter;
    Tone tone{hz};
    float peak = 0;
    for (int n = 0; n < 2 * kSecond; n++) {
        auto block = tone.Block();
        filter.Process(block.data(), true);
        if (n < kSecond) continue;
        for (size_t i = 0; i < kMixBlockFrames; i++) peak = std::max(peak, std::fabs(Tone::At(block, plane, i)));
    }
    return peak;
}

}  // namespace

TEST_CASE("mix low-pass: off, the mix is untouched") {
    MixLowPass filter;
    Tone tone{5000};
    auto block = tone.Block();
    const auto before = block;
    filter.Process(block.data(), false);
    CHECK(block == before);
}

TEST_CASE("mix low-pass: on, lows stay and highs go, on every channel") {
    for (size_t plane = 0; plane < kPlanes; plane++) {
        CAPTURE(plane);
        CHECK(PeakWhenOn(100, plane) == doctest::Approx(0.5).epsilon(0.02));
        // 3 dB down at the cutoff, 12 dB an octave past it
        CHECK(PeakWhenOn(MixLowPass::kLowPassHz, plane) == doctest::Approx(0.5 * 0.7071).epsilon(0.02));
        CHECK(PeakWhenOn(8 * MixLowPass::kLowPassHz, plane) < 0.5 / 50);
    }
}

TEST_CASE("mix low-pass: switched off, the mix comes back whole") {
    MixLowPass filter;
    Tone tone{5000};
    for (int n = 0; n < kSecond; n++) {
        auto block = tone.Block();
        filter.Process(block.data(), true);
    }
    for (int n = 0; n < kSecond; n++) {
        auto block = tone.Block();
        filter.Process(block.data(), false);
    }
    auto block = tone.Block();
    const auto before = block;
    filter.Process(block.data(), false);
    CHECK(block == before);
}

TEST_CASE("mix low-pass: switching it doesn't click") {
    MixLowPass filter;
    Tone tone{200};
    // the most a 200 Hz tone moves in a sample, and a little over
    const float most = float(0.5 * 2.0 * std::numbers::pi * 200 / kMixRate * 1.5);
    float last = 0, jump = 0;
    for (int n = 0; n < 4 * kSecond; n++) {
        auto block = tone.Block();
        filter.Process(block.data(), n >= kSecond && n < 2 * kSecond);
        for (size_t i = 0; i < kMixBlockFrames; i++) {
            const float sample = Tone::At(block, 0, i);
            jump = std::max(jump, std::fabs(sample - last));
            last = sample;
        }
    }
    CHECK(jump < most);
}

TEST_CASE("mix low-pass: a bad sample doesn't stay in it") {
    MixLowPass filter;
    Tone tone{100};
    auto bad = tone.Block();
    Tone::Put(bad, 0, 10, std::numeric_limits<float>::quiet_NaN());
    Tone::Put(bad, 1, 10, std::numeric_limits<float>::infinity());
    filter.Process(bad.data(), true);
    auto block = tone.Block();
    filter.Process(block.data(), true);
    for (size_t plane = 0; plane < 2; plane++) {
        for (size_t i = 0; i < kMixBlockFrames; i++) CHECK(std::isfinite(Tone::At(block, plane, i)));
    }
}
