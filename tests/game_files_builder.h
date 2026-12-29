#pragma once
// Makes the files the game check and the versions (src/Content/game_version.h)
// look at: default.xex headers, archive headers, and whole little versions.

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "src/Content/ark_archive.h"

namespace game_test {

inline constexpr uint32_t kRb3TitleId = 0x45410914;
inline constexpr uint32_t kTu5Timestamp = 0x4E60C7FE;
inline constexpr uint32_t kDiscTimestamp = 0x4C5DE3A7;

// files by path, as disc_test::Files
using Files = std::map<std::string, std::string>;

// an XEX2 header with only the fields the check reads, where Rock Band 3's has
// them: execution info (key 0x40006) and the PE checksum and timestamp (0x18002)
inline std::string XexHeader(uint32_t title_id, uint32_t version, uint32_t pe_timestamp, bool with_timestamp = true) {
    std::string h(0x100, '\0');
    auto put = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; i++) h[at + i] = char(v >> (24 - 8 * i));
    };
    put(0x00, 0x58455832);  // "XEX2"
    put(0x08, 0x100);       // the image starts where the header ends
    put(0x14, with_timestamp ? 2 : 1);
    put(0x18, 0x00040006);
    put(0x1C, 0x40);
    put(0x20, 0x00018002);
    put(0x24, 0x60);
    put(0x40 + 4, version);
    put(0x40 + 8, version);
    put(0x40 + 12, title_id);
    put(0x60 + 4, pe_timestamp);
    return h;
}

inline std::string Le32(uint32_t v) {
    std::string out;
    for (int i = 0; i < 4; i++) out += char(v >> (8 * i));
    return out;
}

// `plain` ciphered as the game's DTB and archive headers are
inline std::string Cipher(const std::string& plain) {
    const std::string seeded = Le32(0x01234567) + plain;
    const std::vector<uint8_t> ciphered =
        band3::content::DecryptDtb(std::vector<uint8_t>(seeded.begin(), seeded.end()));
    return seeded.substr(0, 4) + std::string(ciphered.begin(), ciphered.end());
}

// a file in an archive: "dx/locale/gen/x.dtb" at `offset` across its parts
struct Packed {
    std::string path;
    uint32_t offset = 0;
    uint32_t size = 0;
};

// a version 6 archive header (ark_archive.cpp) listing parts of these names
// and sizes, and these files
inline std::string ArkHeader(const std::vector<std::pair<std::string, uint32_t>>& parts,
                             const std::vector<Packed>& files = {}) {
    const auto text = [](const std::string& s) { return Le32(uint32_t(s.size())) + s; };
    std::string h = Le32(6) + Le32(1) + std::string(16, '\0');
    h += Le32(uint32_t(parts.size())) + Le32(uint32_t(parts.size()));
    for (const auto& part : parts) h += Le32(part.second);
    h += Le32(uint32_t(parts.size()));
    for (const auto& part : parts) h += text("gen/" + part.first);
    h += Le32(0);  // checksums
    std::string blob, offsets, entries;
    const auto name = [&](const std::string& s) {
        offsets += Le32(uint32_t(blob.size()));
        blob += s + '\0';
        return Le32(uint32_t(offsets.size() / 4 - 1));
    };
    for (const Packed& f : files) {
        const size_t cut = f.path.rfind('/');
        const std::string file = name(f.path.substr(cut + 1)), folder = name(f.path.substr(0, cut));
        entries += Le32(f.offset) + Le32(0) + file + folder + Le32(f.size) + Le32(f.size);
    }
    h += Le32(uint32_t(blob.size())) + blob + Le32(uint32_t(offsets.size() / 4)) + offsets;
    h += Le32(uint32_t(files.size())) + entries;
    return Cipher(h);
}

// Deluxe's dx_version.dtb, ciphered: `version` as its rb3dx_version
inline std::string DxVersionDtb(const std::string& version) {
    return Cipher("\1rb3dx_version" + Le32(0x12) + Le32(uint32_t(version.size())) + version);
}

// Title Update 5's three files, made up: `data` is what its archive holds
inline Files Tu5(const std::string& data = "title update") {
    return {{"default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp)},
            {"gen/patch_xbox.hdr", ArkHeader({{"patch_xbox_0.ark", uint32_t(data.size())}},
                                             {{"config/gen/rb3.dtb", 0, uint32_t(data.size())}})},
            {"gen/patch_xbox_0.ark", data}};
}

// Rock Band 3 Deluxe's: `build` as its version file gives it
inline Files Deluxe(const std::string& build = "r1799+abc", const std::string& xex_tail = "deluxe") {
    const std::string dtb = DxVersionDtb(build);
    return {{"default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp) + xex_tail},
            {"gen/patch_xbox.hdr", ArkHeader({{"patch_xbox_0.ark", uint32_t(dtb.size())}},
                                             {{"dx/locale/gen/dx_version.dtb", 0, uint32_t(dtb.size())}})},
            {"gen/patch_xbox_0.ark", dtb}};
}

// a disc's own files
inline Files Disc() {
    return {{"default.xex", XexHeader(kRb3TitleId, 0x100, kDiscTimestamp)},
            {"gen/main_xbox.hdr", ArkHeader({{"main_xbox_0.ark", 9}})},
            {"gen/main_xbox_0.ark", "disc data"}};
}

}  // namespace game_test
