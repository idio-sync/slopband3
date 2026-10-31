#include "character_list.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include "src/Net/http_request.h"
#include "src/Net/json.h"

namespace band3::content {

namespace {

constexpr int kVersion = 1;

// the main archive's char/main/shared/gen/prefabs.milo_xbox
constexpr std::array<std::string_view, 19> kStock = {
    "prefab_dora",      "prefab_duke",     "prefab_female01",        "prefab_female02",
    "prefab_female03",  "prefab_female04", "prefab_female05",        "prefab_forbdrums",
    "prefab_forbguitar", "prefab_forbkeys", "prefab_forbvox",         "prefab_male01",
    "prefab_male03",    "prefab_male04",   "prefab_male05",          "prefab_moosejaw",
    "prefab_motherq",   "prefab_reggae_female01", "prefab_reggae_female02",
};

// the zero width joiner, UTF-8
constexpr std::string_view kJoiner = "\xE2\x80\x8D";

std::string_view Trimmed(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

bool IsUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const size_t extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : SIZE_MAX;
        if (extra == SIZE_MAX || i + extra >= text.size()) return false;
        for (size_t j = 1; j <= extra; j++) {
            if ((static_cast<unsigned char>(text[i + j]) >> 6) != 2) return false;
        }
        i += extra + 1;
    }
    return true;
}

// Latin-1 as UTF-8: the game's own strings aren't all UTF-8
std::string FromLatin1(std::string_view text) {
    std::string out;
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

}

std::string FormatCharacterList(const std::vector<ListedCharacter>& characters) {
    using http::JsonString;
    std::string out = "{\"version\": " + std::to_string(kVersion) + ", \"characters\": [";
    for (size_t i = 0; i < characters.size(); i++) {
        const ListedCharacter& c = characters[i];
        out += i ? ",\n  " : "\n  ";
        out += "{\"name\": " + JsonString(c.name) + ", \"title\": " + JsonString(c.title) +
               ", \"source\": " + JsonString(c.source) + "}";
    }
    return out + "\n]}\n";
}

std::vector<ListedCharacter> ParseCharacterList(std::string_view text) {
    std::vector<ListedCharacter> out;
    const auto json = json::Parse(text);
    if (!json || (*json)["version"].Number(0) != kVersion) return out;
    for (const json::Value& c : (*json)["characters"].Items()) {
        ListedCharacter character;
        character.name = c["name"].Text();
        if (character.name.empty()) continue;
        character.title = c["title"].Text();
        if (character.title.empty()) character.title = TidyCharacterName(character.name);
        character.source = c["source"].Text();
        out.push_back(std::move(character));
    }
    return out;
}

bool IsStockCharacter(std::string_view name) {
    return std::ranges::find(kStock, name) != kStock.end();
}

std::string TidyCharacterName(std::string_view name) {
    if (name.starts_with("prefab_")) name.remove_prefix(7);
    std::string out(name);
    bool word = true;
    for (char& c : out) {
        if (c == '_' || c == '-') {
            c = ' ';
            word = true;
        } else {
            if (word) c = char(std::toupper(static_cast<unsigned char>(c)));
            word = false;
        }
    }
    return out;
}

std::string CleanCharacterTitle(std::string_view title) {
    std::string out = IsUtf8(title) ? std::string(title) : FromLatin1(title);
    for (size_t at = out.find(kJoiner); at != std::string::npos; at = out.find(kJoiner, at)) {
        out.erase(at, kJoiner.size());
    }
    return std::string(Trimmed(out));
}

std::vector<std::string> SplitHiddenCharacters(std::string_view list) {
    std::vector<std::string> out;
    while (!list.empty()) {
        const size_t end = std::min(list.find(';'), list.size());
        const std::string_view name = Trimmed(list.substr(0, end));
        list.remove_prefix(std::min(end + 1, list.size()));
        if (name.empty() || IsStockCharacter(name)) continue;
        if (std::ranges::find(out, name) == out.end()) out.emplace_back(name);
    }
    return out;
}

std::string JoinHiddenCharacters(std::vector<std::string> names) {
    std::ranges::sort(names);
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += ';';
        out += name;
    }
    return out;
}

std::string ToggleHiddenCharacter(std::string_view list, std::string_view name) {
    std::vector<std::string> names = SplitHiddenCharacters(list);
    const auto found = std::ranges::find(names, name);
    if (found != names.end()) {
        names.erase(found);
    } else if (!IsStockCharacter(name)) {
        names.emplace_back(name);
    }
    return JoinHiddenCharacters(std::move(names));
}

size_t StandInIndex(std::string_view name, size_t count) {
    if (count == 0) return 0;
    // FNV-1a
    uint32_t hash = 2166136261u;
    for (const char c : name) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 16777619u;
    }
    return hash % count;
}

}
