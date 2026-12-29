#include "xex_identity.h"

#include <fstream>
#include <string>
#include <vector>

namespace band3::content {

namespace {

// optional header keys; the low byte is the size in words, the value an offset
constexpr uint32_t kExecutionInfo = 0x00040006;  // media id, version, base version, title id
constexpr uint32_t kChecksumTimestamp = 0x00018002;

}  // namespace

std::optional<XexIdentity> XexIdentityIn(std::string_view header) {
    auto word = [&](size_t at) -> std::optional<uint32_t> {
        if (at + 4 > header.size()) return std::nullopt;
        const auto* b = reinterpret_cast<const unsigned char*>(header.data() + at);
        return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
    };
    if (word(0) != 0x58455832) return std::nullopt;  // "XEX2"
    const auto count = word(0x14);
    if (!count) return std::nullopt;

    XexIdentity id;
    for (uint32_t i = 0; i < *count && i < 64; i++) {
        const auto key = word(0x18 + i * 8);
        const auto value = word(0x1C + i * 8);
        if (!key || !value) return std::nullopt;
        if (*key == kExecutionInfo) {
            const auto version = word(*value + 4);
            const auto title_id = word(*value + 12);
            if (!version || !title_id) return std::nullopt;
            id.version = *version;
            id.title_id = *title_id;
        } else if (*key == kChecksumTimestamp) {
            const auto timestamp = word(*value + 4);
            if (!timestamp) return std::nullopt;
            id.pe_timestamp = *timestamp;
        }
    }
    return id;
}

std::optional<XexIdentity> ReadXexIdentity(const std::filesystem::path& xex) {
    std::ifstream file(xex, std::ios::binary);
    if (!file) return std::nullopt;
    std::string header(kMaxXexHeader, '\0');
    file.read(header.data(), header.size());
    header.resize(static_cast<size_t>(file.gcount()));
    return XexIdentityIn(header);
}

std::optional<XexIdentity> ReadXexIdentity(const GameSource& files, std::string_view path) {
    const auto file = files.Open(path);
    if (!file) return std::nullopt;
    std::vector<uint8_t> header(kMaxXexHeader);
    const auto read = file->Read(0, header);
    if (!read) return std::nullopt;
    return XexIdentityIn(std::string_view(reinterpret_cast<const char*>(header.data()), *read));
}

}  // namespace band3::content
