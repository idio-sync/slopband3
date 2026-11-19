#pragma once
// Classic clothes: Rock Band 1/2 clothing items Rock Band 3 lacks, remade as
// Rock Band 3 items (made outside the repo, from the old games' files) and
// listed in the game folder's char/main/classic/clothes.txt, one per line:
//
//   item <TAB> gender <TAB> type <TAB> boutique <TAB> name [<TAB> description]
//
// e.g. "baseballtee_chicagonight  female  torso  boutique_tshirts  Chicago Nightlife Tee";
// boutique "-" for none (hats, bandanas). Each item whose file,
// char/main/<type's folder>/<gender>/gen/<item>.milo_xbox, is in
// the game folder goes on the end of the creator's catalogue ($syscfg assets)
// before the game reads it, and its name and description are shown where the
// game's locale has none (src/Hooks/classic_clothes.cpp). An item the game has
// already is left alone. Lines starting with # are comments. Pure logic,
// tested in tests/classic_clothes_test.cpp.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::classic_clothes {

inline constexpr std::string_view kListFile = "char/main/classic/clothes.txt";
inline constexpr size_t kMaxSymbol = 64;
inline constexpr size_t kMaxText = 200;

// the catalogue's clothing types (ui/customize/assets.dta) and the char/main folder each one's
// items are in: hats are kept with hair, bandanas with facial hair
struct TypeFolder {
    std::string_view type, folder;
};
inline constexpr TypeFolder kTypes[] = {
    {"torso", "torso"},     {"legs", "legs"},       {"feet", "feet"},         {"hands", "hands"},
    {"hair", "hair"},       {"hat", "hair"},        {"wrist", "wrist"},       {"glasses", "glasses"},
    {"rings", "rings"},     {"earrings", "earrings"}, {"piercings", "piercings"}, {"facehair", "facehair"},
    {"bandana", "facehair"}, {"eyebrows", "eyebrows"}};

inline std::string_view TypeFolderOf(std::string_view type) {
    for (const TypeFolder& t : kTypes) {
        if (t.type == type) return t.folder;
    }
    return {};
}

struct Item {
    std::string item, gender, type, boutique, name, description;
};

// lower-case letters, digits and _: a symbol the game's own items use
inline bool IsSymbol(std::string_view s) {
    if (s.empty() || s.size() > kMaxSymbol) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// shown text: printable, no quotes or braces (it is never run as script, but
// keep it plain), at most kMaxText bytes
inline bool IsText(std::string_view s) {
    if (s.size() > kMaxText) return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F || c == '"' || c == '{' || c == '}') return false;
    }
    return true;
}

inline std::optional<Item> ParseLine(std::string_view line) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    std::vector<std::string_view> f;
    size_t start = 0;
    for (;;) {
        const size_t tab = line.find('\t', start);
        f.push_back(line.substr(start, tab == std::string_view::npos ? std::string_view::npos : tab - start));
        if (tab == std::string_view::npos) break;
        start = tab + 1;
    }
    if (f.size() < 5 || f.size() > 6) return std::nullopt;
    Item it{std::string(f[0]), std::string(f[1]), std::string(f[2]), std::string(f[3]),
            std::string(f[4]), f.size() == 6 ? std::string(f[5]) : std::string()};
    if (!IsSymbol(it.item) || (it.gender != "male" && it.gender != "female")) return std::nullopt;
    if (TypeFolderOf(it.type).empty()) return std::nullopt;
    // "-": no boutique (hats, bandanas and the like aren't sold in one)
    if (it.boutique == "-") {
        it.boutique.clear();
    } else if (!it.boutique.starts_with("boutique_") || !IsSymbol(it.boutique)) {
        return std::nullopt;
    }
    if (it.name.empty() || !IsText(it.name) || !IsText(it.description)) return std::nullopt;
    return it;
}

struct Parsed {
    std::vector<Item> items;
    size_t bad_lines = 0;   // lines that aren't comments, blank or items
};

// the list's items, the first of each name kept
inline Parsed Parse(std::string_view text) {
    Parsed out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        std::string_view trimmed = line;
        while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == ' ')) trimmed.remove_suffix(1);
        if (trimmed.empty() || trimmed.front() == '#') {
            if (end == text.size()) break;
            continue;
        }
        if (auto it = ParseLine(line)) {
            bool dup = false;
            for (const Item& o : out.items) dup |= o.item == it->item;
            if (!dup) out.items.push_back(std::move(*it));
        } else {
            out.bad_lines++;
        }
        if (end == text.size()) break;
    }
    return out;
}

// the folder and file the item's milo is in
inline std::string Folder(const Item& it) {
    return "char/main/" + std::string(TypeFolderOf(it.type)) + "/" + it.gender + "/gen";
}
inline std::string FileName(const Item& it) { return it.item + ".milo_xbox"; }

// the script that puts the item on the end of the creator's catalogue, unless
// the catalogue has an item of that name already (the game's or Deluxe's)
inline std::string Script(const Item& it) {
    std::string entry = it.item + " (gender " + it.gender + ") (type " + it.type + ")";
    if (!it.boutique.empty()) entry += " (boutique " + it.boutique + ")";
    return "{unless {find_exists $syscfg assets " + it.item + "} {push_back {find $syscfg assets} (" + entry + ")}}";
}

}  // namespace band3::classic_clothes
