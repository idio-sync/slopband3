#include "tu5_xex.h"

#include <algorithm>
#include <string_view>

#include "src/Content/xex_identity.h"
#include "src/Net/sha1.h"

namespace band3::content {

namespace {

constexpr uint32_t kMagic = 0x58455832;  // "XEX2"
constexpr uint32_t kFileFormat = 0x000003FF;
constexpr uint32_t kDeltaPatch = 0x000005FF;
constexpr size_t kSignature = 8, kSignatureSize = 0x100;  // in the security info
constexpr uint32_t kBasicCompression = 1;

// "UPDATE:" in Title Update 5's image (guest address 0x82089B40)
constexpr size_t kPatchDrive = 0x89B40;
constexpr std::string_view kUpdateDrive{"UPDATE:\0", 8};
constexpr std::string_view kGameDrive{"D:\0\0\0\0\0\0", 8};

constexpr std::array<uint8_t, 20> kTu5Image = {0xA0, 0x58, 0x7B, 0x90, 0xD6, 0xE5, 0xA9, 0xBA, 0xC0, 0xDE,
                                               0x6D, 0xF2, 0x9D, 0x23, 0x9C, 0x32, 0xE4, 0x44, 0x27, 0xC1};

// the signature's digest in the default.xex Title Update 5 goes on
constexpr XexPatchInfo kTu5Patch{
    .update = 5,
    .base_signature = {0xCD, 0xF6, 0x36, 0x57, 0x87, 0xAF, 0xE0, 0x0B, 0x14, 0x0E,
                       0xD2, 0x0E, 0xC3, 0x66, 0xA1, 0x75, 0xA1, 0x5F, 0x0B, 0x5B}};

std::optional<uint32_t> Word(std::span<const uint8_t> bytes, size_t at) {
    if (at > bytes.size() || bytes.size() - at < 4) return std::nullopt;
    return uint32_t(bytes[at]) << 24 | uint32_t(bytes[at + 1]) << 16 | uint32_t(bytes[at + 2]) << 8 | bytes[at + 3];
}

// where an optional header's data is
std::optional<uint32_t> Find(std::span<const uint8_t> xex, uint32_t wanted) {
    if (Word(xex, 0) != kMagic) return std::nullopt;
    const uint32_t count = Word(xex, 0x14).value_or(0);
    for (uint32_t i = 0; i < count && i < 64; i++) {
        if (Word(xex, 0x18 + i * 8) == wanted) return Word(xex, 0x1C + i * 8);
    }
    return std::nullopt;
}

}  // namespace

std::optional<XexPatchInfo> ReadXexPatch(std::span<const uint8_t> xexp) {
    // its size, the version it makes, the one it goes on, the signature's digest
    const auto at = Find(xexp, kDeltaPatch);
    if (!at || !Word(xexp, size_t(*at) + 28)) return std::nullopt;
    XexPatchInfo info;
    info.update = *Word(xexp, size_t(*at) + 4) >> 8 & 0xFFFF;  // major.minor.build.qfe: the build
    std::copy_n(xexp.begin() + *at + 12, info.base_signature.size(), info.base_signature.begin());
    return info;
}

bool PatchFits(const XexPatchInfo& patch, std::span<const uint8_t> xex) {
    const auto security = Word(xex, 0x10);
    if (Word(xex, 0) != kMagic || !security) return false;
    const size_t at = size_t(*security) + kSignature;
    if (at > xex.size() || xex.size() - at < kSignatureSize) return false;
    return net::Sha1(xex.subspan(at, kSignatureSize)) == patch.base_signature;
}

bool HasDiscXex(const GameSource& copy) {
    const auto file = copy.Open("default.xex");
    if (!file) return false;
    std::vector<uint8_t> header(kMaxXexHeader);
    const auto read = file->Read(0, header);
    return read && PatchFits(kTu5Patch, std::span(header).first(*read));
}

std::string WriteXex(std::vector<uint8_t> headers, std::span<const uint8_t> image, std::vector<uint8_t>& xex) {
    const auto format = Find(headers, kFileFormat);
    const auto start = Word(headers, 8);
    const auto size = format ? Word(headers, *format) : std::nullopt;
    const auto kind = format ? Word(headers, size_t(*format) + 4) : std::nullopt;
    if (!start || *start != headers.size() || !size || !kind || (*kind & 0xFFFF) != kBasicCompression) {
        return "its headers aren't as expected";
    }
    xex = std::move(headers);
    xex[size_t(*format) + 4] = xex[size_t(*format) + 5] = 0;  // not encrypted
    size_t at = 0;
    for (size_t run = 8; run + 8 <= *size; run += 8) {
        const auto data = Word(xex, *format + run), zeros = Word(xex, *format + run + 4);
        if (!data || !zeros || uint64_t(*data) + *zeros > image.size() - at) return "its headers don't fit its image";
        const auto kept = image.subspan(at, *data), left_out = image.subspan(at + *data, *zeros);
        if (std::any_of(left_out.begin(), left_out.end(), [](uint8_t b) { return b != 0; })) {
            return "its headers don't fit its image";
        }
        xex.insert(xex.end(), kept.begin(), kept.end());
        at += size_t(*data) + *zeros;
    }
    return at == image.size() ? "" : "its headers don't fit its image";
}

bool ReadPatchFromGame(std::span<uint8_t> image) {
    if (image.size() < kPatchDrive + kUpdateDrive.size()) return false;
    const auto drive = image.subspan(kPatchDrive, kUpdateDrive.size());
    if (!std::equal(drive.begin(), drive.end(), kUpdateDrive.begin(),
                    [](uint8_t a, char b) { return a == uint8_t(b); })) {
        return false;
    }
    std::copy(kGameDrive.begin(), kGameDrive.end(), drive.begin());
    return true;
}

bool IsTu5Image(std::span<const uint8_t> image) { return net::Sha1(image) == kTu5Image; }

}  // namespace band3::content
