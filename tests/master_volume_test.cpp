// Checks band3's own volume (src/Audio/master_volume.cpp): the slider's curve,
// mute, and the gain applied to the game's big-endian float mix in place.

#include <doctest/doctest.h>
#include <bit>
#include <cstring>
#include <vector>
#include "src/Audio/master_volume.h"

using namespace band3::audio;

namespace {

std::vector<uint8_t> BigEndian(const std::vector<float>& samples) {
    std::vector<uint8_t> out(samples.size() * 4);
    for (size_t i = 0; i < samples.size(); i++) {
        const uint32_t bits = std::byteswap(std::bit_cast<uint32_t>(samples[i]));
        std::memcpy(out.data() + i * 4, &bits, 4);
    }
    return out;
}

float At(const std::vector<uint8_t>& data, size_t i) {
    uint32_t bits;
    std::memcpy(&bits, data.data() + i * 4, 4);
    return std::bit_cast<float>(std::byteswap(bits));
}

}  // namespace

TEST_CASE("master volume: the curve, and mute") {
    CHECK(GainFor(100, false) == 1.0f);
    CHECK(GainFor(50, false) == doctest::Approx(0.25f));
    CHECK(GainFor(0, false) == 0.0f);
    CHECK(GainFor(150, false) == 1.0f);
    CHECK(GainFor(-5, false) == 0.0f);
    CHECK(GainFor(100, true) == 0.0f);
    CHECK(GainFor(30, true) == 0.0f);
}

TEST_CASE("master volume: set, held to 0-100, and read back") {
    SetVolume(40);
    SetMuted(false);
    CHECK(Volume() == 40);
    CHECK(MasterGain() == doctest::Approx(0.16f));
    SetMuted(true);
    CHECK(Muted());
    CHECK(MasterGain() == 0.0f);
    // the volume is kept under the mute
    SetMuted(false);
    CHECK(Volume() == 40);
    SetVolume(300);
    CHECK(Volume() == 100);
    SetVolume(-1);
    CHECK(Volume() == 0);
    // as every start is
    SetVolume(100);
    CHECK(MasterGain() == 1.0f);
}

TEST_CASE("master volume: the saved level multiplies on top, held to 0-200") {
    SetVolume(100);
    SetMuted(false);
    SetLevel(125);
    CHECK(Level() == 125);
    CHECK(MasterGain() == doctest::Approx(1.25f));
    SetVolume(50);
    CHECK(MasterGain() == doctest::Approx(0.3125f));
    SetMuted(true);
    CHECK(MasterGain() == 0.0f);
    SetMuted(false);
    SetLevel(500);
    CHECK(Level() == kMaxLevel);
    SetLevel(-4);
    CHECK(Level() == 0);
    CHECK(MasterGain() == 0.0f);
    SetVolume(100);
    SetLevel(100);
    CHECK(MasterGain() == 1.0f);
}

TEST_CASE("master volume: the soft limit passes quiet samples and never reaches 1") {
    CHECK(SoftLimit(0.5f) == 0.5f);
    CHECK(SoftLimit(-0.8f) == -0.8f);
    CHECK(SoftLimit(0.9f) > 0.85f);
    CHECK(SoftLimit(0.9f) < 0.9f);
    CHECK(SoftLimit(1.25f) < 1.0f);
    CHECK(SoftLimit(1.25f) > SoftLimit(1.0f));
    CHECK(SoftLimit(-1.25f) == -SoftLimit(1.25f));
    CHECK(SoftLimit(100.0f) <= 1.0f);
}

TEST_CASE("master volume: a gain over 1 is limited, the peak with it") {
    std::vector<uint8_t> data = BigEndian({0.4f, -0.96f});
    const float peak = ScaleBigEndianFloats(data.data(), 2, 1.25f);
    CHECK(At(data, 0) == doctest::Approx(0.5f));
    CHECK(At(data, 1) > -1.0f);
    CHECK(At(data, 1) < -0.9f);
    CHECK(peak == doctest::Approx(-At(data, 1)));
}

TEST_CASE("master volume: big-endian floats scaled in place, and their peak") {
    std::vector<uint8_t> data = BigEndian({0.5f, -0.8f, 0.0f, 0.25f});
    CHECK(ScaleBigEndianFloats(data.data(), 4, 0.5f) == doctest::Approx(0.4f));
    CHECK(At(data, 0) == doctest::Approx(0.25f));
    CHECK(At(data, 1) == doctest::Approx(-0.4f));
    CHECK(At(data, 2) == 0.0f);
    CHECK(At(data, 3) == doctest::Approx(0.125f));

    // at 1 the bytes aren't touched, and the peak is still measured
    const std::vector<uint8_t> before = BigEndian({0.1f, -0.9f});
    std::vector<uint8_t> same = before;
    CHECK(ScaleBigEndianFloats(same.data(), 2, 1.0f) == doctest::Approx(0.9f));
    CHECK(same == before);

    std::vector<uint8_t> silent = BigEndian({0.7f, -0.7f});
    CHECK(ScaleBigEndianFloats(silent.data(), 2, 0.0f) == 0.0f);
    CHECK(At(silent, 0) == 0.0f);
}
