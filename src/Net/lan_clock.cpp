#include "lan_clock.h"

#include <algorithm>
#include <cmath>

namespace band3::lan {

void ClockEstimate::Add(const ClockSample& s) {
    if (s.t3 < s.t0 || s.t2 < s.t1) return;
    // the guest's wait minus the host's time answering: the two legs' delays together
    const int64_t round_trip = (s.t3 - s.t0) - (s.t2 - s.t1);
    if (round_trip < 0) return;
    // each leg's delay taken as half the round trip
    const Kept kept{((s.t1 - s.t0) + (s.t2 - s.t3)) / 2, round_trip};
    if (samples_.size() < kKept) {
        samples_.push_back(kept);
    } else {
        samples_[next_] = kept;
        next_ = (next_ + 1) % kKept;
    }
}

std::vector<ClockEstimate::Kept> ClockEstimate::Best() const {
    if (samples_.size() < kMinSamples) return {};
    std::vector<Kept> best = samples_;
    std::sort(best.begin(), best.end(),
              [](const Kept& a, const Kept& b) { return a.round_trip_us < b.round_trip_us; });
    best.resize(best.size() / 4);
    return best;
}

std::optional<int64_t> ClockEstimate::OffsetUs() const {
    std::vector<Kept> best = Best();
    if (best.empty()) return std::nullopt;
    // the median, so one sample in the quarter with lopsided legs can't pull it
    std::sort(best.begin(), best.end(),
              [](const Kept& a, const Kept& b) { return a.offset_us < b.offset_us; });
    return best[best.size() / 2].offset_us;
}

std::optional<int64_t> ClockEstimate::RoundTripUs() const {
    const std::vector<Kept> best = Best();
    if (best.empty()) return std::nullopt;
    return best[best.size() / 2].round_trip_us;
}

double Follower::Update(int64_t guest_now_us, double guest_song_ms, bool guest_playing,
                        const HostSongTime& host, int64_t offset_us, double own_audio_lag_ms) {
    // Only the time since the previous update, held or not, buys slew: a pause
    // mustn't save up a correction to spend at once when the song resumes.
    const double elapsed_ms =
        last_us_ ? static_cast<double>(std::max<int64_t>(guest_now_us - *last_us_, 0)) / 1000.0
                 : 0.0;
    last_us_ = guest_now_us;
    if (!guest_playing || !host.playing) {
        // the hold counts time followed: an error from before a pause is measured again
        over_since_us_.reset();
        return correction_ms_;
    }

    const double host_song_ms =
        host.song_ms + static_cast<double>(guest_now_us + offset_us - host.host_us) / 1000.0;
    const double target = host_song_ms - host.audio_lag_ms + own_audio_lag_ms;
    const double error = guest_song_ms + correction_ms_ - target;

    if (following_) worst_ms_ = std::max(worst_ms_, std::abs(error));
    // over kJumpMs since when, in guest time; an update back under it starts over
    if (std::abs(error) <= kJumpMs) {
        over_since_us_.reset();
    } else if (!over_since_us_) {
        over_since_us_ = guest_now_us;
    }
    const bool held_long_enough =
        over_since_us_ &&
        static_cast<double>(guest_now_us - *over_since_us_) / 1000.0 >= jump_hold_ms_;
    if (!following_ || held_long_enough) {
        correction_ms_ = target - guest_song_ms;
        following_ = true;
        ++jumps_;
        over_since_us_.reset();
    } else {
        const double limit = max_slew_ * elapsed_ms;
        correction_ms_ += std::clamp(-error, -limit, limit);
    }
    error_ms_ = guest_song_ms + correction_ms_ - target;
    return correction_ms_;
}

void WindowMean::Add(int64_t now_us, double value) {
    if (count_ > 0 && now_us - start_us_ >= window_us_) {
        last_ = sum_ / count_;
        worst_ = std::max(worst_, std::abs(*last_));
        sum_ = 0;
        count_ = 0;
    }
    if (count_ == 0) start_us_ = now_us;
    sum_ += value;
    ++count_;
}

}  // namespace band3::lan
