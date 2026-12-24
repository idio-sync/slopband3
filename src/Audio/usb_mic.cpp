#include "usb_mic.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <utility>

namespace band3::audio::usb_mic {

namespace {

std::string_view Trim(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    return s;
}

char Lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

}

float GainRatio(float gain) {
    const float g = std::clamp(gain, 0.0f, 1.0f);
    // a straight line through (0, kMinGainRatio) and (kNormalGain, 1), as
    // processGain interpolates between the device's limits; written around 1
    // so kNormalGain gives exactly unity
    return 1.0f + (1.0f - kMinGainRatio) * (g / kNormalGain - 1.0f);
}

void ApplyGain(std::span<uint8_t> pcm, float ratio) {
    if (ratio == 1.0f) return;
    for (size_t i = 0; i + 1 < pcm.size(); i += 2) {
        const auto sample = static_cast<int16_t>(static_cast<uint16_t>(pcm[i] << 8 | pcm[i + 1]));
        const long scaled = std::clamp(std::lround(sample * ratio), -32768L, 32767L);
        const auto bits = static_cast<uint16_t>(static_cast<int16_t>(scaled));
        pcm[i] = static_cast<uint8_t>(bits >> 8);
        pcm[i + 1] = static_cast<uint8_t>(bits);
    }
}

float MonitorGain(bool playing, bool muted, float volume) {
    if (!playing || muted) return 0.0f;
    return std::clamp(volume, 0.0f, kMaxMonitorGain);
}

bool MonitorFallenBehind(size_t queued) { return queued > kMaxMonitorQueuedBytes; }

std::vector<std::string> ParseDeviceList(std::string_view list) {
    std::vector<std::string> names;
    if (Trim(list).empty()) return names;
    while (true) {
        const size_t comma = list.find(',');
        names.emplace_back(Trim(list.substr(0, comma)));
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return names;
}

bool NameMatches(std::string_view device, std::string_view wanted) {
    if (wanted.empty()) return false;
    const auto it = std::ranges::search(device, wanted, {}, Lower, Lower);
    return !it.empty();
}

ToneSource::ToneSource(double hz, Clock::time_point start, int16_t amplitude)
    : step_(2 * std::numbers::pi * hz / kSampleRate), amplitude_(amplitude), start_(start) {}

size_t ToneSource::Read(std::span<uint8_t> out, Clock::time_point now) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - start_);
    if (elapsed.count() <= 0) return 0;
    const uint64_t due = static_cast<uint64_t>(elapsed.count()) * kSampleRate / 1'000'000;
    if (due <= produced_) return 0;

    constexpr uint64_t kMaxOwed = kMaxBacklogBytes / 2;
    if (due - produced_ > kMaxOwed) produced_ = due - kMaxOwed;

    const size_t count = static_cast<size_t>(std::min<uint64_t>(due - produced_, out.size() / 2));
    for (size_t i = 0; i < count; i++) {
        const auto sample = static_cast<int16_t>(std::lround(amplitude_ * std::sin(phase_)));
        const auto bits = static_cast<uint16_t>(sample);
        out[i * 2] = static_cast<uint8_t>(bits >> 8);
        out[i * 2 + 1] = static_cast<uint8_t>(bits);
        phase_ += step_;
        if (phase_ >= 2 * std::numbers::pi) phase_ -= 2 * std::numbers::pi;
    }
    produced_ += count;
    return count * 2;
}

Action Slot::Next(bool source_ready, Clock::time_point now) const {
    if (connected_) return source_ready ? Action::kFeed : Action::kDisconnect;
    if (source_ready && now >= retry_) return Action::kConnect;
    return Action::kWait;
}

void Slot::Connected(bool accepted, Clock::time_point now) {
    connected_ = accepted;
    retry_ = accepted ? Clock::time_point{} : now + kConnectRetry;
}

void Slot::Disconnected() {
    connected_ = false;
    retry_ = {};
}

void Watchdog::Reset(Clock::time_point now) {
    last_audio_ = last_sound_ = sound_since_ = now;
    next_try_ = {};
    reopens_ = 0;
    awaiting_sound_ = false;
}

bool Watchdog::Fed(size_t bytes, bool sound, Clock::time_point now) {
    if (bytes > 0) last_audio_ = now;
    if (!sound) return false;
    if (now - last_sound_ >= kSoundGap) sound_since_ = now;
    last_sound_ = now;
    if (reopens_ > 0 && now - sound_since_ >= kSteadySound) {
        reopens_ = 0;
        next_try_ = {};
    }
    return std::exchange(awaiting_sound_, false);
}

Watchdog::Fault Watchdog::Due(Clock::time_point now) const {
    if (now < next_try_) return Fault::kNone;
    if (now - last_audio_ >= kNoAudio) return Fault::kNoAudio;
    if (reopen_on_zeros_ && now - last_sound_ >= kOnlyZeros) return Fault::kOnlyZeros;
    return Fault::kNone;
}

void Watchdog::Reopened(Clock::time_point now) {
    reopens_++;
    awaiting_sound_ = true;
    last_audio_ = last_sound_ = sound_since_ = now;
    next_try_ = now + (reopens_ < kQuickRetries ? kQuickRetry : kSlowRetry);
}

}
