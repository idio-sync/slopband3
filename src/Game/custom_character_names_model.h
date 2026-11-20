#pragma once
// Custom character names: the game folder's optional
// char/main/custom/characters/names.txt names custom characters
// (src/Hooks/custom_characters.cpp), which otherwise show their prefab's name.
// One per line, UTF-8:
//
//   prefab_name <TAB> Display Name
//
// e.g. "prefab_my_singer  My Singer". A listed character in the custom
// characters folder shows the name where the game's locale has none (the
// Locale::Localize hook in src/Hooks/modifiers.cpp). Lines starting with # are
// comments; the first line for a name wins. Beside names.txt, any
// names_<anything>.txt in the folder is read too, after it and in name order,
// so each pack of characters dropped in can bring its own file without
// overwriting another's (names.txt, read first, wins over them all). The files
// are made outside the repo, with the characters. Pure logic, tested in
// tests/custom_character_names_test.cpp.

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "src/Hooks/milo_scene_paths.h"

namespace band3::custom_character_names {

inline constexpr std::string_view kFolder = "char/main/custom/characters";
inline constexpr std::string_view kNamesFile = "char/main/custom/characters/names.txt";
inline constexpr size_t kMaxText = 100;

namespace detail {
inline std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}
}  // namespace detail

// "names.txt", or "names_<one or more characters>.txt" (any case): a names file
inline bool IsNamesFile(std::string_view file) {
    const std::string low = detail::Lower(file);
    if (low == "names.txt") return true;
    return low.size() > 10 && low.starts_with("names_") && low.ends_with(".txt") &&
           low.find_first_of("/\\") == std::string::npos;
}

// the names files among a folder's files, in the order they're read: names.txt
// first, then the others by name (any case)
inline std::vector<std::string> NamesFilesInOrder(const std::vector<std::string>& files) {
    std::vector<std::string> out;
    for (const std::string& f : files) {
        if (IsNamesFile(f)) out.push_back(f);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        const std::string la = detail::Lower(a), lb = detail::Lower(b);
        const bool ma = la == "names.txt", mb = lb == "names.txt";
        if (ma != mb) return ma;
        return la != lb ? la < lb : a < b;
    });
    return out;
}

// well-formed UTF-8 with no control characters, quotes or braces (it is never
// run as script, but keep it plain), at most kMaxText bytes
inline bool IsText(std::string_view s) {
    if (s.empty() || s.size() > kMaxText) return false;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7F || c == '"' || c == '{' || c == '}') return false;
            i++;
            continue;
        }
        size_t extra = 0;
        unsigned int code = 0;
        if (c >= 0xC2 && c <= 0xDF) {
            extra = 1;
            code = c & 0x1F;
        } else if (c >= 0xE0 && c <= 0xEF) {
            extra = 2;
            code = c & 0x0F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            extra = 3;
            code = c & 0x07;
        } else {
            return false;
        }
        if (i + extra >= s.size()) return false;  // cut short
        for (size_t k = 1; k <= extra; k++) {
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) return false;
            code = (code << 6) | (d & 0x3F);
        }
        // overlong, surrogates, past U+10FFFF, and C1 controls
        if ((extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000) || code > 0x10FFFF ||
            (code >= 0xD800 && code <= 0xDFFF) || (code >= 0x80 && code <= 0x9F)) {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

// a custom character's name, as the custom characters folder's files have them
inline bool IsCharacterName(std::string_view name) {
    return !name.empty() && CustomCharacterName(std::string(name) + ".milo_xbox") == name;
}

// "prefab_name<TAB>Display Name" (a CR at the end is fine); spaces around
// the name shown are dropped
inline std::optional<std::pair<std::string, std::string>> ParseLine(std::string_view line) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    const size_t tab = line.find('\t');
    if (tab == std::string_view::npos) return std::nullopt;
    const std::string_view name = line.substr(0, tab);
    std::string_view text = line.substr(tab + 1);
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (!IsCharacterName(name) || !IsText(text)) return std::nullopt;
    return std::make_pair(std::string(name), std::string(text));
}

struct Parsed {
    std::map<std::string, std::string, std::less<>> names;  // prefab -> name shown
    size_t bad_lines = 0;  // lines that aren't comments, blank or names
};

inline Parsed Parse(std::string_view text) {
    Parsed out;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);  // a BOM, as Notepad may save
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        std::string_view trimmed = line;
        while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == ' ')) trimmed.remove_suffix(1);
        if (trimmed.empty() || trimmed.front() == '#') continue;
        if (auto entry = ParseLine(line)) {
            out.names.emplace(std::move(entry->first), std::move(entry->second));  // the first wins
        } else {
            out.bad_lines++;
        }
    }
    return out;
}

// a later file's names added to an earlier one's: a name already there keeps
// its text
inline void MergeInto(Parsed& into, const Parsed& later) {
    for (const auto& [prefab, text] : later.names) into.names.emplace(prefab, text);
    into.bad_lines += later.bad_lines;
}

}  // namespace band3::custom_character_names
