#include "master_volume.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>

namespace band3::audio {

namespace {

std::atomic<int> g_volume{100};
std::atomic<bool> g_muted{false};
std::atomic<float> g_peak{0.0f};
std::atomic<int> g_level{100};

// SoftLimit's knee: quieter samples pass as they are
constexpr float kKnee = 0.8f;

}  // namespace

void SetLevel(int percent) { g_level.store(std::clamp(percent, 0, kMaxLevel), std::memory_order_relaxed); }

int Level() { return g_level.load(std::memory_order_relaxed); }

float SoftLimit(float sample) {
    const float magnitude = std::fabs(sample);
    // a NaN stays as it is: the comparison is false
    if (!(magnitude > kKnee)) return sample;
    const float room = 1.0f - kKnee;
    const float limited = kKnee + room * std::tanh((magnitude - kKnee) / room);
    return sample < 0.0f ? -limited : limited;
}

void SetVolume(int percent) { g_volume.store(std::clamp(percent, 0, 100), std::memory_order_relaxed); }

void SetMuted(bool muted) { g_muted.store(muted, std::memory_order_relaxed); }

int Volume() { return g_volume.load(std::memory_order_relaxed); }

bool Muted() { return g_muted.load(std::memory_order_relaxed); }

float MasterGain() { return GainFor(Volume(), Muted()) * static_cast<float>(Level()) / 100.0f; }

float GainFor(int percent, bool muted) {
    if (muted) return 0.0f;
    const float level = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
    return level * level;
}

float ScaleBigEndianFloats(uint8_t* data, size_t count, float gain) {
    float peak = 0.0f;
    for (size_t i = 0; i < count; i++) {
        uint8_t* at = data + i * 4;
        uint32_t bits;
        std::memcpy(&bits, at, 4);
        float sample = std::bit_cast<float>(std::byteswap(bits));
        if (gain != 1.0f) {
            sample *= gain;
            // louder than the game made it: rounded off short of full scale
            // instead of clipping
            if (gain > 1.0f) sample = SoftLimit(sample);
            bits = std::byteswap(std::bit_cast<uint32_t>(sample));
            std::memcpy(at, &bits, 4);
        }
        // a NaN isn't louder than anything
        if (std::fabs(sample) > peak) peak = std::fabs(sample);
    }
    return peak;
}

void NoteMixPeak(float peak) { g_peak.store(peak, std::memory_order_relaxed); }

float MixPeak() { return g_peak.load(std::memory_order_relaxed); }

}  // namespace band3::audio
