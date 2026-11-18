#include "sha256.h"

#include <algorithm>
#include <cstring>

namespace band3::net {

namespace {

constexpr std::array<uint32_t, 8> kStart = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

uint32_t RotateRight(uint32_t value, int bits) { return (value >> bits) | (value << (32 - bits)); }

}  // namespace

Sha256::Sha256() : state_(kStart) {}

// One 64-byte block into the running state.
void Sha256::Compress(const uint8_t* block) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t{block[i * 4]} << 24) | (uint32_t{block[i * 4 + 1]} << 16) |
               (uint32_t{block[i * 4 + 2]} << 8) | uint32_t{block[i * 4 + 3]};
    }
    for (int i = 16; i < 64; i++) {
        const uint32_t s0 = RotateRight(w[i - 15], 7) ^ RotateRight(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = RotateRight(w[i - 2], 17) ^ RotateRight(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 64; i++) {
        const uint32_t s1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
        const uint32_t choose = (e & f) ^ (~e & g);
        const uint32_t t1 = h + s1 + choose + kRound[i] + w[i];
        const uint32_t s0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
        const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::Update(std::span<const uint8_t> data) {
    total_ += data.size();
    size_t at = 0;
    // fill a block begun by an earlier piece first
    if (block_used_) {
        const size_t take = std::min(data.size(), block_.size() - block_used_);
        std::memcpy(block_.data() + block_used_, data.data(), take);
        block_used_ += take;
        at = take;
        if (block_used_ < block_.size()) return;
        Compress(block_.data());
        block_used_ = 0;
    }
    for (; data.size() - at >= block_.size(); at += block_.size()) Compress(data.data() + at);
    if (at < data.size()) {
        std::memcpy(block_.data(), data.data() + at, data.size() - at);
        block_used_ = data.size() - at;
    }
}

void Sha256::Update(std::string_view data) {
    Update(std::span(reinterpret_cast<const uint8_t*>(data.data()), data.size()));
}

std::array<uint8_t, 32> Sha256::Finish() {
    // a 1 bit, zeros, then the length in bits: into this block, or one more
    const uint64_t bits = total_ * 8;
    block_[block_used_++] = 0x80;
    if (block_used_ > block_.size() - 8) {
        std::memset(block_.data() + block_used_, 0, block_.size() - block_used_);
        Compress(block_.data());
        block_used_ = 0;
    }
    std::memset(block_.data() + block_used_, 0, block_.size() - 8 - block_used_);
    for (int i = 0; i < 8; i++) block_[block_.size() - 1 - i] = static_cast<uint8_t>(bits >> (i * 8));
    Compress(block_.data());

    std::array<uint8_t, 32> digest;
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 4; j++) digest[i * 4 + j] = static_cast<uint8_t>(state_[i] >> (24 - j * 8));
    }
    *this = Sha256();
    return digest;
}

std::string Hex(std::span<const uint8_t> bytes) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t b : bytes) {
        out += kDigits[b >> 4];
        out += kDigits[b & 0xf];
    }
    return out;
}

std::string Sha256Hex(std::string_view data) {
    Sha256 hash;
    hash.Update(data);
    return Hex(hash.Finish());
}

}
