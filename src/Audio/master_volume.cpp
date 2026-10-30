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

}  // namespace

void SetVolume(int percent) { g_volume.store(std::clamp(percent, 0, 100), std::memory_order_relaxed); }

void SetMuted(bool muted) { g_muted.store(muted, std::memory_order_relaxed); }

int Volume() { return g_volume.load(std::memory_order_relaxed); }

bool Muted() { return g_muted.load(std::memory_order_relaxed); }

float MasterGain() { return GainFor(Volume(), Muted()); }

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
