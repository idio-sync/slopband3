#include "crt_audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace band3::groovy {

namespace {

float BigEndianFloat(const uint8_t* p) {
    const uint32_t u = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    float f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

int16_t ToS16(float v) {
    if (!(v == v)) return 0;  // NaN
    const float s = std::clamp(v, -1.0f, 1.0f) * 32767.0f;
    return int16_t(std::lround(s));
}

}  // namespace

void FoldBlock(const uint8_t* planar_be, const Fold& fold, std::vector<float>& out) {
    const size_t at = out.size();
    out.resize(at + size_t(kMixFrames) * 2);
    float* o = out.data() + at;
    auto ch = [&](int c, int i) { return BigEndianFloat(planar_be + (size_t(c) * kMixFrames + i) * 4); };
    for (int i = 0; i < kMixFrames; i++) {
        const float fl = ch(0, i), fr = ch(1, i), c = ch(2, i), lf = ch(3, i), bl = ch(4, i),
                    br = ch(5, i);
        const float shared = fold.center * c + fold.lfe * lf;
        o[2 * i] = (fl + shared + fold.surround * bl) * fold.scale;
        o[2 * i + 1] = (fr + shared + fold.surround * br) * fold.scale;
    }
}

void CrtAudio::Push(const float* stereo, size_t frames) {
    kept_.insert(kept_.end(), stereo, stereo + frames * 2);
    if (Kept() > kMost) {
        // the oldest go: the MiSTer stopped asking, or the game ran ahead
        const size_t drop = Kept() - size_t(kTarget);
        kept_.erase(kept_.begin(), kept_.begin() + std::ptrdiff_t(drop * 2));
        pos_ = 0;
        dropped_ += drop;
    }
}

void CrtAudio::Take(size_t frames, std::vector<uint8_t>& out) {
    // steer by the fill, smoothed over ~1 s of fields so a block's arrival
    // doesn't swing it
    fill_avg_ += (double(Kept()) - fill_avg_) * 0.02;
    const double err = std::clamp((fill_avg_ - kTarget) / kFullSwing, -1.0, 1.0);
    ratio_ = 1 + err * kMaxDrift;
    out.resize(frames * 4);
    uint8_t* o = out.data();
    const size_t kept = Kept();
    bool short_of = false;
    for (size_t i = 0; i < frames; i++) {
        const size_t a = size_t(pos_);
        float l = 0, r = 0;
        if (a + 1 < kept) {
            const float t = float(pos_ - double(a));
            l = kept_[2 * a] + (kept_[2 * a + 2] - kept_[2 * a]) * t;
            r = kept_[2 * a + 1] + (kept_[2 * a + 3] - kept_[2 * a + 1]) * t;
            pos_ += ratio_;
        } else {
            short_of = true;
        }
        const int16_t sl = ToS16(l), sr = ToS16(r);
        o[4 * i] = uint8_t(sl);
        o[4 * i + 1] = uint8_t(uint16_t(sl) >> 8);
        o[4 * i + 2] = uint8_t(sr);
        o[4 * i + 3] = uint8_t(uint16_t(sr) >> 8);
    }
    if (short_of) underruns_++;
    // what's been read goes, keeping the frame the next sample starts from
    const size_t used = std::min(size_t(pos_), kept);
    kept_.erase(kept_.begin(), kept_.begin() + std::ptrdiff_t(used * 2));
    pos_ -= double(used);
    if (short_of) pos_ = 0;
}

void CrtAudio::Reset() { *this = CrtAudio(); }

size_t FieldFrames(double field_rate, double& carry) {
    if (!(field_rate > 0)) return 0;
    carry += kAudioRate / field_rate;
    const size_t n = size_t(carry);
    carry -= double(n);
    return n;
}

}  // namespace band3::groovy
