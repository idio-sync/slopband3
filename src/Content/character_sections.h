#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The overshell's character list in sections (src/Hooks/character_sections.cpp)
// and the Characters screen's bands: which section a character is in, how the
// list's rows are put in order, and the Recent and Favorites lists. Rock Band 3
// Deluxe's characters carry their franchise in their title ("[FN] Fry"), so
// most sections come from that tag; a few are fixed. See
// docs/superpowers/specs/2026-11-22-overshell-character-sections-design.md.

namespace band3::content {

// a section always listed (when it has anyone), in the rules' order
struct FixedSection {
    std::string title;
    // titles' franchise tags, as written between the brackets
    std::vector<std::string> tags;
    // prefab name prefixes ("prefab_classic_")
    std::vector<std::string> prefixes;
    // the game's own 19 (IsStockCharacter)
    bool stock = false;
};

struct SectionRules {
    std::vector<FixedSection> fixed;
    // other tags' section titles; tags with the same title share a section,
    // and a tag not here is its own section, titled by the tag
    std::map<std::string, std::string> tag_titles;
    // a tag's section with fewer goes to `other`
    size_t min_size = 3;
    std::string other = "Other";
};

const SectionRules& DefaultSectionRules();
// rules from a file (band3_character_sections.json in the user data root):
// {"version": 1, "sections": [{"title":, "tags": [], "prefixes": [], "stock":}],
//  "tag_titles": {"PKMN": "Pokémon"}, "min_section_size": 3, "other": "Other"};
// none when it can't be read
std::optional<SectionRules> ParseSectionRules(std::string_view json);

// "[FN] Fry" -> "FN"; empty for a title without one
std::string FranchiseTag(std::string_view title);

struct SectionedCharacter {
    std::string name;   // prefab_fn_fry
    std::string title;  // [FN] Fry
};

struct Section {
    std::string title;
    // into the characters given, in their order
    std::vector<size_t> members;
};

// every character in one section: the fixed ones first, then the tags'
// sections by title, then `other`; empty sections left out
std::vector<Section> Sections(const std::vector<SectionedCharacter>& characters, const SectionRules& rules);

// A row of the game's list (CharProvider) as the arrangement sees it
struct GameRow {
    enum Kind {
        kLead,         // None or Create New: stays on top
        kOwnHeader,    // the profile's own characters' title (kept)
        kOtherHeader,  // the game's other titles ("Prefabs"; dropped)
        kOwn,          // a profile's own character
        kPrefab,
    } kind;
    std::string name;
    std::string title;
    bool current = false;
};

struct ListRow {
    bool header = false;
    // a game row's copy: into the rows given
    size_t game = 0;
    // a header's
    std::string title;
    // the row the list starts on, and shows as the player's (one at most)
    bool current = false;
};

inline constexpr std::string_view kRecentTitle = "Recent";
inline constexpr std::string_view kFavoritesTitle = "Favorites";
inline constexpr size_t kRecentCount = 5;

// The list in sections: the lead rows, Recent (the current character, then
// `recent` newest first, kRecentCount in all) when `with_recent`, Favorites,
// the profile's own characters under the game's title for them, then the
// prefabs in Sections. Recent and Favorites repeat characters listed further
// down. A prefab the game lists twice is listed once.
std::vector<ListRow> ArrangeCharacterList(const std::vector<GameRow>& rows, const std::vector<std::string>& recent,
                                          const std::set<std::string>& favorites, const SectionRules& rules,
                                          bool with_recent);

// `name` first in a profile's recent list, without repeats, `keep` at most
std::vector<std::string> PushRecent(std::vector<std::string> list, std::string_view name,
                                    size_t keep = kRecentCount);

// band3_recent_characters.json: each profile's recent characters, newest first
using RecentCharacters = std::map<std::string, std::vector<std::string>>;
std::string FormatRecentCharacters(const RecentCharacters& recent);
RecentCharacters ParseRecentCharacters(std::string_view json);

// favorite_characters' names, separated by ';', in order and without repeats
// (stock characters too)
std::vector<std::string> SplitFavoriteCharacters(std::string_view list);
// sorted, so saves don't reorder it
std::string JoinFavoriteCharacters(std::vector<std::string> names);
std::string ToggleFavoriteCharacter(std::string_view list, std::string_view name);

// the files, in the user data root; any thread
SectionRules LoadSectionRules();
RecentCharacters LoadRecentCharacters();
void KeepRecentCharacters(const RecentCharacters& recent);

}
