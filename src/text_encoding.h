#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The game's own strings are Latin-1, not all UTF-8 (an "é" in a custom
// song's name or path is one byte, 0xE9); the SDK's path and string
// functions take UTF-8, and throw on what isn't.

namespace band3::text {

inline bool IsUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const size_t extra = c < 0x80          ? 0
                             : (c >> 5) == 6   ? 1
                             : (c >> 4) == 14  ? 2
                             : (c >> 3) == 30  ? 3
                                               : SIZE_MAX;
        if (extra == SIZE_MAX || i + extra >= text.size()) return false;
        for (size_t j = 1; j <= extra; j++)
            if ((static_cast<unsigned char>(text[i + j]) >> 6) != 2) return false;
        i += extra + 1;
    }
    return true;
}

// Latin-1 as UTF-8
inline std::string FromLatin1(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x80) {
            out += ch;
        } else {
            out += char(0xC0 | (c >> 6));
            out += char(0x80 | (c & 0x3F));
        }
    }
    return out;
}

// `text` if it's UTF-8, else read as Latin-1
inline std::string AsUtf8(std::string_view text) {
    return IsUtf8(text) ? std::string(text) : FromLatin1(text);
}

}  // namespace band3::text
