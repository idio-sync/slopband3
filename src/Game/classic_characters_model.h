#pragma once
// Classic characters: Rock Band 1/2's stock characters remade as Rock Band 3
// prefabs, each a saved BandCharDesc in the game folder at
// char/main/classic/characters/gen/<prefab name> (made outside the repo, from
// the old games' recipes), added to the game's characters as they load
// (src/Hooks/custom_characters.cpp). Their outfits are Rock Band 3's own
// clothes and instruments, so nothing of the game's is replaced. A character's
// name is its save's Hmx::Object note. Pure logic, tested in
// tests/classic_characters_test.cpp.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace band3::classic_characters {

inline constexpr std::string_view kFolder = "char/main/classic/characters/gen";
inline constexpr size_t kMaxName = 64;

// prefab_ then letters, digits, _ and -, as the game's own prefab names
inline bool IsCharacterFile(std::string_view name) {
    if (name.size() > kMaxName || !name.starts_with("prefab_") || name.size() == 7) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// The note of a saved BandCharDesc (rev 0x11): u32 rev, then Hmx::Object's
// u32 rev, type string, props byte (0: none) and note string, big-endian
inline std::optional<std::string> SavedNote(std::span<const uint8_t> b) {
    size_t p = 0;
    auto u32 = [&](uint32_t& v) {
        if (p + 4 > b.size()) return false;
        v = (uint32_t(b[p]) << 24) | (uint32_t(b[p + 1]) << 16) | (uint32_t(b[p + 2]) << 8) | b[p + 3];
        p += 4;
        return true;
    };
    auto str = [&](std::string& s) {
        uint32_t n = 0;
        if (!u32(n) || n > 256 || p + n > b.size()) return false;
        s.assign(reinterpret_cast<const char*>(b.data() + p), n);
        p += n;
        return true;
    };
    uint32_t rev = 0, object_rev = 0;
    std::string type, note;
    if (!u32(rev) || rev != 0x11 || !u32(object_rev) || object_rev != 2 || !str(type)) return std::nullopt;
    if (p >= b.size() || b[p] != 0) return std::nullopt;   // props, which these never have
    p++;
    if (!str(note) || note.empty()) return std::nullopt;
    return note;
}

}  // namespace band3::classic_characters
