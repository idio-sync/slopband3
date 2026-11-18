#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace band3::net {

// SHA-256 (FIPS 180-4), to check a downloaded update's zip against the digest
// GitHub lists for it (src/Net/update_install.h). Fed in pieces as the
// download arrives.
class Sha256 {
public:
    Sha256();
    void Update(std::span<const uint8_t> data);
    void Update(std::string_view data);
    // the digest of everything given; the hash starts over after it
    std::array<uint8_t, 32> Finish();

private:
    void Compress(const uint8_t* block);

    std::array<uint32_t, 8> state_;
    std::array<uint8_t, 64> block_{};
    size_t block_used_ = 0;
    uint64_t total_ = 0;
};

// bytes as lowercase hex digits, two apiece
std::string Hex(std::span<const uint8_t> bytes);

// the SHA-256 of `data` as 64 lowercase hex digits
std::string Sha256Hex(std::string_view data);

}
