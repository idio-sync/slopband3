#pragma once
#include <cstdint>
#include <functional>
#include <span>

// Raw deflate, unpacked in pieces: zip_reader.h's files too big to hold in
// memory (Rock Band 3 Deluxe's archive is up to 1.3 GB). Pure. Data in memory
// goes through stb_image's instead.

namespace band3::zip {

// fills as much of its buffer as it can and says how much; 0 at the data's end
using ByteReader = std::function<size_t(std::span<uint8_t> into)>;
// the next bytes unpacked; false stops there
using ByteWriter = std::function<bool(std::span<const uint8_t> bytes)>;

enum class InflateResult {
    kDone,
    kBroken,   // not deflate, or it ends early
    kStopped,  // `write` said so
};

InflateResult Inflate(const ByteReader& read, const ByteWriter& write);

}
