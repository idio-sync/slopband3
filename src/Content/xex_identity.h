#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "src/Content/game_source.h"

// Which game, and which build of it, a default.xex is.

namespace band3::content {

inline constexpr uint32_t kRockBand3Title = 0x45410914;
// Title Update 5's executable, the one band3 is recompiled from. Every Rock
// Band 3 Deluxe xex keeps its time (they patch its code in place); the disc's
// is 0x4C5DE3A7
inline constexpr uint32_t kTu5PeTimestamp = 0x4E60C7FE;

// What an xex's header says it is. A field the header doesn't have is 0.
struct XexIdentity {
    uint32_t title_id = 0;
    uint32_t version = 0;       // packed major.minor.build.qfe; TU5's is 0x501
    uint32_t pe_timestamp = 0;  // when the executable inside was linked: which build it is

    bool IsRockBand3() const { return title_id == kRockBand3Title; }
    // a build of Rock Band 3 band3 can run
    bool Runs() const { return IsRockBand3() && pe_timestamp == kTu5PeTimestamp; }
};

// the most of an xex the header takes, far more than any real one's (Rock Band
// 3's is 0x3000)
inline constexpr size_t kMaxXexHeader = 0x10000;

// nullopt when the file can't be read or isn't an XEX2 file. Reads only the
// header, which isn't encrypted or compressed even when the image is.
std::optional<XexIdentity> ReadXexIdentity(const std::filesystem::path& xex);
// the same for a file of the game's ("default.xex")
std::optional<XexIdentity> ReadXexIdentity(const GameSource& files, std::string_view path);
// the same for an xex's first bytes
std::optional<XexIdentity> XexIdentityIn(std::string_view header);

}  // namespace band3::content
