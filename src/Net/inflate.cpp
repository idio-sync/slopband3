#include "inflate.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace band3::zip {

namespace {

constexpr size_t kWindow = 32768;            // as far back as a match reaches
constexpr size_t kOut = kWindow + (1 << 18);
constexpr size_t kIn = 1 << 16;
constexpr int kMaxBits = 15;
constexpr int kFastBits = 10;

constexpr std::array<uint16_t, 29> kLengthBase = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<uint8_t, 29> kLengthExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                  2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<uint16_t, 30> kDistanceBase = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                                    33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                                    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<uint8_t, 30> kDistanceExtra = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                                    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct Broken {};
struct Stopped {};

// deflate's bits, the lowest of each byte first
class Bits {
public:
    explicit Bits(const ByteReader& read) : read_(read), in_(kIn) {}

    // at least `n` (up to 48) bits in hand; zeros past the data's end, which
    // Take then finds weren't there
    void Need(int n) {
        while (count_ < n) {
            if (at_ == size_) Refill();
            const uint64_t byte = at_ < size_ ? in_[at_++] : (past_++, 0);
            bits_ |= byte << count_;
            count_ += 8;
        }
    }
    uint32_t Peek(int n) const { return uint32_t(bits_ & ((uint64_t{1} << n) - 1)); }
    void Drop(int n) {
        bits_ >>= n;
        count_ -= n;
        // the zeros made up past the end are the last bits in hand
        if (past_ && count_ < past_ * 8) throw Broken{};
    }
    uint32_t Take(int n) {
        Need(n);
        const uint32_t v = Peek(n);
        Drop(n);
        return v;
    }
    void ToByte() { Drop(count_ & 7); }

private:
    void Refill() {
        if (ended_) return;
        at_ = 0;
        size_ = read_(in_);
        ended_ = size_ == 0;
    }

    const ByteReader& read_;
    std::vector<uint8_t> in_;
    size_t at_ = 0, size_ = 0;
    bool ended_ = false;
    uint64_t bits_ = 0;
    int count_ = 0;
    int past_ = 0;
};

// codes by their lengths: the short ones looked up at once, the rest found a
// bit at a time (canonical codes of a length are consecutive)
class Codes {
public:
    // false when more codes are given than there are
    bool Build(std::span<const uint8_t> lengths) {
        counts_.fill(0);
        fast_.fill(0);
        for (const uint8_t l : lengths) counts_[l]++;
        counts_[0] = 0;
        int left = 1;
        for (int l = 1; l <= kMaxBits; l++) {
            left = left * 2 - counts_[l];
            if (left < 0) return false;
        }
        std::array<uint16_t, kMaxBits + 2> start{};
        std::array<uint32_t, kMaxBits + 2> code{};
        for (int l = 1; l <= kMaxBits; l++) {
            start[l + 1] = uint16_t(start[l] + counts_[l]);
            code[l + 1] = (code[l] + counts_[l]) << 1;
        }
        for (size_t symbol = 0; symbol < lengths.size(); symbol++) {
            const int l = lengths[symbol];
            if (!l) continue;
            symbols_[start[l]++] = uint16_t(symbol);
            const uint32_t c = code[l]++;
            if (l > kFastBits) continue;
            uint32_t reversed = 0;
            for (int i = 0; i < l; i++) reversed |= ((c >> i) & 1) << (l - 1 - i);
            for (uint32_t i = reversed; i < fast_.size(); i += 1u << l) fast_[i] = uint16_t(symbol << 4 | l);
        }
        return true;
    }

    // the next symbol; the caller has asked for kMaxBits
    int Next(Bits& in) const {
        if (const uint16_t f = fast_[in.Peek(kFastBits)]) {
            in.Drop(f & 15);
            return f >> 4;
        }
        const uint32_t bits = in.Peek(kMaxBits);
        int code = 0, first = 0, index = 0;
        for (int l = 1; l <= kMaxBits; l++) {
            code |= int(bits >> (l - 1)) & 1;
            const int count = counts_[l];
            if (code - count < first) {
                in.Drop(l);
                return symbols_[size_t(index + code - first)];
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        throw Broken{};
    }

private:
    std::array<uint16_t, kMaxBits + 1> counts_{};
    std::array<uint16_t, 288> symbols_{};
    std::array<uint16_t, 1 << kFastBits> fast_{};
};

// what's unpacked: handed over as its buffer fills, the last window kept
class Out {
public:
    explicit Out(const ByteWriter& write) : write_(write), out_(kOut) {}

    void Put(uint8_t byte) {
        if (at_ == kOut) Slide();
        out_[at_++] = byte;
    }
    void Copy(size_t length, size_t distance) {
        if (distance > at_) throw Broken{};
        if (at_ + length > kOut) Slide();
        // a match may reach into itself, so a byte at a time
        const uint8_t* from = out_.data() + at_ - distance;
        uint8_t* to = out_.data() + at_;
        for (size_t i = 0; i < length; i++) to[i] = from[i];
        at_ += length;
    }
    void Flush() {
        if (at_ > given_ && !write_(std::span(out_).subspan(given_, at_ - given_))) throw Stopped{};
        given_ = at_;
    }

private:
    void Slide() {
        Flush();
        std::memmove(out_.data(), out_.data() + at_ - kWindow, kWindow);
        at_ = given_ = kWindow;
    }

    const ByteWriter& write_;
    std::vector<uint8_t> out_;
    size_t at_ = 0, given_ = 0;
};

void Stored(Bits& in, Out& out) {
    in.ToByte();
    const uint32_t length = in.Take(16);
    if ((in.Take(16) ^ 0xffff) != length) throw Broken{};
    for (uint32_t i = 0; i < length; i++) out.Put(uint8_t(in.Take(8)));
}

void Coded(Bits& in, Out& out, const Codes& literals, const Codes& distances) {
    for (;;) {
        // the longest of all: 15 bits, 5 more, then 15 and 13 more
        in.Need(48);
        const int symbol = literals.Next(in);
        if (symbol < 256) {
            out.Put(uint8_t(symbol));
            continue;
        }
        if (symbol == 256) return;
        const size_t l = size_t(symbol - 257);
        if (l >= kLengthBase.size()) throw Broken{};
        const size_t length = kLengthBase[l] + in.Peek(kLengthExtra[l]);
        in.Drop(kLengthExtra[l]);
        const size_t d = size_t(distances.Next(in));
        if (d >= kDistanceBase.size()) throw Broken{};
        const size_t distance = kDistanceBase[d] + in.Peek(kDistanceExtra[d]);
        in.Drop(kDistanceExtra[d]);
        out.Copy(length, distance);
    }
}

void FixedCodes(Codes& literals, Codes& distances) {
    std::array<uint8_t, 288> lengths;
    for (size_t i = 0; i < lengths.size(); i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    literals.Build(lengths);
    std::array<uint8_t, 30> five;
    five.fill(5);
    distances.Build(five);
}

void ReadCodes(Bits& in, Codes& literals, Codes& distances) {
    constexpr std::array<uint8_t, 19> kOrder = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const size_t literal_count = in.Take(5) + 257, distance_count = in.Take(5) + 1, length_count = in.Take(4) + 4;
    if (literal_count > 286 || distance_count > 30) throw Broken{};
    std::array<uint8_t, 19> length_lengths{};
    for (size_t i = 0; i < length_count; i++) length_lengths[kOrder[i]] = uint8_t(in.Take(3));
    Codes length_codes;
    if (!length_codes.Build(length_lengths)) throw Broken{};
    std::array<uint8_t, 286 + 30> lengths{};
    const size_t count = literal_count + distance_count;
    for (size_t i = 0; i < count;) {
        in.Need(kMaxBits + 7);
        const int symbol = length_codes.Next(in);
        if (symbol < 16) {
            lengths[i++] = uint8_t(symbol);
            continue;
        }
        if (symbol == 16 && i == 0) throw Broken{};
        const uint8_t value = symbol == 16 ? lengths[i - 1] : 0;
        const size_t repeat = symbol == 16 ? 3 + in.Take(2) : symbol == 17 ? 3 + in.Take(3) : 11 + in.Take(7);
        if (i + repeat > count) throw Broken{};
        for (size_t r = 0; r < repeat; r++) lengths[i++] = value;
    }
    const std::span all(lengths);
    if (!literals.Build(all.first(literal_count)) || !distances.Build(all.subspan(literal_count, distance_count))) {
        throw Broken{};
    }
}

}  // namespace

InflateResult Inflate(const ByteReader& read, const ByteWriter& write) {
    Bits in(read);
    Out out(write);
    try {
        for (bool last = false; !last;) {
            last = in.Take(1) != 0;
            const uint32_t type = in.Take(2);
            if (type == 0) {
                Stored(in, out);
            } else if (type == 3) {
                throw Broken{};
            } else {
                Codes literals, distances;
                if (type == 1) {
                    FixedCodes(literals, distances);
                } else {
                    ReadCodes(in, literals, distances);
                }
                Coded(in, out, literals, distances);
            }
        }
        out.Flush();
    } catch (const Broken&) {
        return InflateResult::kBroken;
    } catch (const Stopped&) {
        return InflateResult::kStopped;
    }
    return InflateResult::kDone;
}

}
