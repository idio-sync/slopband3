#include "src/Video/visualizer_audio.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

namespace band3::visualizer {

namespace {

// the dB below a series' loud end (its 95th percentile) that reads as silence
constexpr double kRangeDb = 30.0;
// a series this quiet throughout is silent: a part with no sound
constexpr double kSilentRms = 1e-4;

int PartNamed(std::string_view name) {
    if (name == "drum" || name == "drums") return kDrums;
    if (name == "bass") return kBass;
    if (name == "guitar") return kGuitar;
    if (name == "keys") return kKeys;
    if (name == "vocals") return kVocals;
    return -1;
}

// one-pole low-pass's coefficient for a cutoff at this rate
double OnePole(double cutoff, int rate) {
    return 1.0 - std::exp(-2.0 * std::numbers::pi * cutoff / double(rate));
}

// a series' values as 0..255: dB from kRangeDb under its 95th percentile to it
template <size_t N>
void Scale(const std::vector<std::array<float, N>>& rms, size_t k, std::vector<std::array<uint8_t, N>>& out,
           bool* present) {
    std::vector<float> sorted;
    sorted.reserve(rms.size());
    for (const auto& f : rms) sorted.push_back(f[k]);
    if (sorted.empty()) return;
    const size_t at = size_t(double(sorted.size() - 1) * 0.95);
    std::nth_element(sorted.begin(), sorted.begin() + ptrdiff_t(at), sorted.end());
    const double loud = sorted[at];
    const bool any = loud > kSilentRms;
    if (present) *present = any;
    const double top = 20.0 * std::log10(std::max(loud, kSilentRms));
    for (size_t i = 0; i < rms.size(); i++) {
        double v = 0;
        if (any) {
            const double db = 20.0 * std::log10(std::max<double>(rms[i][k], 1e-9));
            v = std::clamp((db - (top - kRangeDb)) / kRangeDb, 0.0, 1.0);
        }
        out[i][k] = uint8_t(std::lround(v * 255.0));
    }
}

}

StemMap StemsFor(const std::optional<content::DtaTracks>& tracks, int channels) {
    StemMap map;
    std::vector<bool> taken(size_t(std::max(0, channels)), false);
    if (tracks) {
        for (const int c : tracks->crowd) {
            if (c < channels) {
                map.crowd.push_back(c);
                taken[size_t(c)] = true;
            }
        }
        for (const auto& [name, list] : tracks->parts) {
            const int part = PartNamed(name);
            if (part < 0) continue;
            for (const int c : list) {
                if (c >= channels || taken[size_t(c)]) continue;
                map.channels[size_t(part)].push_back(c);
                taken[size_t(c)] = true;
            }
        }
    }
    for (int c = 0; c < channels; c++) {
        if (!taken[size_t(c)]) map.channels[kBacking].push_back(c);
    }
    return map;
}

void FeatureBuilder::Add(const video::AudioBlock& block) {
    if (block.frames <= 0 || block.channels <= 0 || block.rate <= 0) return;
    if (rate_ == 0) {
        rate_ = block.rate;
        hop_ = std::max(1, int(std::lround(rate_ / AudioFeatures::kRate)));
        low_k_ = OnePole(150.0, rate_);
        mid_k_ = OnePole(2500.0, rate_);
    }
    if (int(part_of_.size()) != block.channels) {
        part_of_.assign(size_t(block.channels), -1);
        counts_ = {};
        for (int p = 0; p < kPartCount; p++) {
            for (const int c : stems_.channels[size_t(p)]) {
                if (c < block.channels) {
                    part_of_[size_t(c)] = p;
                    counts_[size_t(p)]++;
                }
            }
        }
    }
    std::array<double, kPartCount> sample{};
    for (int i = 0; i < block.frames; i++) {
        sample.fill(0.0);
        double mix = 0;
        int mixed = 0;
        for (int c = 0; c < block.channels; c++) {
            const int part = part_of_[size_t(c)];
            if (part < 0) continue;
            const double v = block.samples[size_t(c) * size_t(block.frames) + size_t(i)];
            sample[size_t(part)] += v;
            mix += v;
            mixed++;
        }
        for (int p = 0; p < kPartCount; p++) {
            if (counts_[size_t(p)] == 0) continue;
            const double v = sample[size_t(p)] / counts_[size_t(p)];
            sums_[size_t(p)] += v * v;
        }
        if (mixed) mix /= mixed;
        low_ += low_k_ * (mix - low_);
        mid_low_ += mid_k_ * (mix - mid_low_);
        const double bands[kBandCount] = {low_, mid_low_ - low_, mix - mid_low_};
        for (int b = 0; b < kBandCount; b++) band_sums_[size_t(b)] += bands[b] * bands[b];
        if (++in_frame_ >= hop_) EndFrame();
    }
}

void FeatureBuilder::EndFrame() {
    std::array<float, kPartCount> rms{};
    std::array<float, kBandCount> band{};
    for (int p = 0; p < kPartCount; p++) rms[size_t(p)] = float(std::sqrt(sums_[size_t(p)] / in_frame_));
    for (int b = 0; b < kBandCount; b++) band[size_t(b)] = float(std::sqrt(band_sums_[size_t(b)] / in_frame_));
    rms_.push_back(rms);
    band_rms_.push_back(band);
    sums_ = {};
    band_sums_ = {};
    in_frame_ = 0;
}

AudioFeatures FeatureBuilder::Finish() {
    if (in_frame_ > 0) EndFrame();
    AudioFeatures out;
    out.levels.resize(rms_.size());
    out.bands.resize(band_rms_.size());
    for (size_t p = 0; p < kPartCount; p++) Scale(rms_, p, out.levels, &out.present[p]);
    for (size_t b = 0; b < kBandCount; b++) Scale(band_rms_, b, out.bands, nullptr);
    return out;
}

void LiveBands::Add(const float* mono, size_t frames, int rate) {
    if (!frames || rate <= 0) return;
    const double low_k = OnePole(150.0, rate), mid_k = OnePole(2500.0, rate);
    std::array<double, kBandCount> sums{};
    for (size_t i = 0; i < frames; i++) {
        const double v = mono[i];
        low_ += low_k * (v - low_);
        mid_low_ += mid_k * (v - mid_low_);
        const double bands[kBandCount] = {low_, mid_low_ - low_, v - mid_low_};
        for (int b = 0; b < kBandCount; b++) sums[size_t(b)] += bands[b] * bands[b];
    }
    const float seconds = float(frames) / float(rate);
    for (int b = 0; b < kBandCount; b++) {
        const float db = 20.0f * std::log10(std::max(1e-9f, float(std::sqrt(sums[size_t(b)] / double(frames)))));
        float& top = top_db_[size_t(b)];
        top = std::max(db, top - seconds);  // falls a decibel a second
        const float v = std::clamp((db - (top - float(kRangeDb))) / float(kRangeDb), 0.0f, 1.0f);
        // quick up, slower down, as a meter
        float& shown = shown_[size_t(b)];
        shown = v > shown ? v : std::max(v, shown - seconds * 3.0f);
        level_[size_t(b)] = shown;
    }
}

AudioFrame LiveBands::Levels() const {
    AudioFrame f;
    f.band = level_;
    f.level[kBacking] = std::max({level_[kLow], level_[kMid], level_[kHigh]});
    return f;
}

AudioFrame AudioFeatures::At(double t) const {
    AudioFrame f;
    if (levels.empty() || !(t >= 0)) return f;
    const double at = t * kRate;
    const size_t i = size_t(at);
    if (i + 1 >= levels.size()) return f;
    const float w = float(at - double(i));
    for (size_t p = 0; p < kPartCount; p++)
        f.level[p] = (levels[i][p] * (1 - w) + levels[i + 1][p] * w) / 255.0f;
    for (size_t b = 0; b < kBandCount; b++)
        f.band[b] = (bands[i][b] * (1 - w) + bands[i + 1][b] * w) / 255.0f;
    return f;
}

}
