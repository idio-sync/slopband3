#pragma once
// Classic (Rock Band 1/2) sound banks: Rock Band 3's banks rebuilt with the
// older games' sounds for the cues they share (out/rb12_probe/tools/sfxgraft.py),
// kept in the game folder under sfx/classic/, new paths. With ingame_sounds
// classic, a bank the game opens is read from there instead, when it's there.
// Pure logic, tested in tests/classic_sounds_test.cpp; src/Hooks/file.cpp asks.

#include <cctype>
#include <string>
#include <string_view>

namespace band3::classic_sounds {

// The banks there are classic versions of, as the game opens them
inline constexpr std::string_view kBanks[] = {
    "sfx/gen/ingame_bank.milo_xbox",
};

inline bool SameText(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = static_cast<char>(std::tolower(static_cast<unsigned char>(a[i])));
        char y = static_cast<char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (x == '\\') x = '/';
        if (y == '\\') y = '/';
        if (x != y) return false;
    }
    return true;
}

// The classic bank's path for a bank the game opens, or empty if it has none
inline std::string ClassicPath(std::string_view path) {
    for (std::string_view bank : kBanks) {
        if (SameText(path, bank)) return "sfx/classic/" + std::string(bank.substr(4));
    }
    return {};
}

// The path to read instead of path: the classic bank's, with ingame_sounds
// classic and the file there (exists(path)); else empty
template <typename Exists>
std::string Alternate(std::string_view path, std::string_view setting, Exists&& exists) {
    if (setting != "classic") return {};
    std::string classic = ClassicPath(path);
    return !classic.empty() && exists(classic) ? classic : std::string();
}

}  // namespace band3::classic_sounds
