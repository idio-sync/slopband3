#pragma once
// Makes the package an Xbox 360 downloads a title update as: an STFS package
// with a default.xexp, which only says what it goes on, and the archive.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "game_files_builder.h"
#include "src/Net/sha1.h"
#include "stfs_builder.h"

namespace update_test {

inline void PutWord(std::string& bytes, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) bytes[at + i] = char(v >> (24 - 8 * i));
}

// a disc's default.xex, long enough to have the signature an update looks at
// (its security info is at 0: the signature is the 256 bytes from 8)
inline std::string DiscXex(const std::string& tail = "the original disc") {
    return game_test::XexHeader(game_test::kRb3TitleId, 0x100, game_test::kDiscTimestamp) + tail;
}

// a default.xexp for Title Update `update`, to go on `base`
inline std::string Xexp(const std::string& base, uint32_t update = 5) {
    std::string h(0x100, '\0');
    PutWord(h, 0, 0x58455832);
    PutWord(h, 0x14, 1);
    PutWord(h, 0x18, 0x000005FF);
    PutWord(h, 0x1C, 0x40);
    PutWord(h, 0x40 + 4, update << 8 | 1);
    const auto digest =
        band3::net::Sha1(std::vector<uint8_t>(base.begin() + 8, base.begin() + 0x108));
    std::copy(digest.begin(), digest.end(), h.begin() + 0x40 + 12);
    return h;
}

// a package of default.xexp and the archive of `version` (game_test::Tu5())
inline std::string Package(const std::string& xexp, const game_test::Files& version = game_test::Tu5()) {
    const std::vector<std::pair<std::string, std::string>> files = {
        {"default.xexp", xexp},
        {"patch_xbox.hdr", version.at("gen/patch_xbox.hdr")},
        {"patch_xbox_0.ark", version.at("gen/patch_xbox_0.ark")}};
    std::vector<stfs_test::FileSpec> specs = {{"gen", 0xFFFF, true, false, {}, 0}};
    uint32_t block = 1;
    for (const auto& [name, data] : files) {
        stfs_test::FileSpec spec{name, uint16_t(name == "default.xexp" ? 0xFFFF : 0), false, true, {},
                                 uint32_t(data.size())};
        for (size_t at = 0; at < data.size(); at += 0x1000) spec.blocks.push_back(block++);
        specs.push_back(spec);
    }
    stfs_test::Built built = stfs_test::Build(0, block, specs, game_test::kRb3TitleId, 0x000B0000);
    for (size_t i = 0; i < files.size(); i++) {
        const std::string& data = files[i].second;
        for (size_t at = 0; at < data.size(); at++) {
            built.bytes[stfs_test::kDataStart +
                        uint64_t(stfs_test::DataBlock(specs[i + 1].blocks[at / 0x1000], 0)) * 0x1000 + at % 0x1000] =
                uint8_t(data[at]);
        }
    }
    return {built.bytes.begin(), built.bytes.end()};
}

}  // namespace update_test
