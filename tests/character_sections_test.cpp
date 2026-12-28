// Checks the character list's sections (src/Content/character_sections.cpp).

#include <doctest/doctest.h>
#include <set>
#include <string>
#include <vector>
#include "src/Content/character_sections.h"

using namespace band3::content;

namespace {

std::vector<std::string> Titles(const std::vector<Section>& sections) {
    std::vector<std::string> out;
    for (const Section& s : sections) out.push_back(s.title);
    return out;
}

// the rows as text: "# Title" for a header, the game row's name otherwise,
// "*" after the current one
std::vector<std::string> Describe(const std::vector<ListRow>& list, const std::vector<GameRow>& rows) {
    std::vector<std::string> out;
    for (const ListRow& r : list) {
        std::string text = r.header ? "# " + r.title : rows[r.game].kind == GameRow::kOwnHeader ? "# own" : rows[r.game].name;
        if (r.current) text += "*";
        out.push_back(text);
    }
    return out;
}

}  // namespace

TEST_CASE("a title's franchise tag") {
    CHECK(FranchiseTag("[FN] Fry") == "FN");
    CHECK(FranchiseTag("  [ GTA:SA ]  Big Smoke") == "GTA:SA");
    CHECK(FranchiseTag("Classic Guitarist 26").empty());
    CHECK(FranchiseTag("[unclosed").empty());
}

TEST_CASE("characters fall into the fixed sections, the tags' and Other") {
    const std::vector<SectionedCharacter> characters = {
        {"prefab_fn_fry", "[Futurama] Fry"},       // 0: a tag of one: Other
        {"prefab_male01", "Male 1"},               // 1: stock
        {"prefab_fn_axo", "[FN] Axo"},             // 2: Fortnite
        {"prefab_classic_guitar0", "Classic 26"},  // 3: classic
        {"prefab_pkmn_a", "[PKMN] A"},             // 4..6: Pokémon (3)
        {"prefab_pkmn_b", "[pkmn] B"},
        {"prefab_pkmn_c", "[PKMN] C"},
        {"prefab_gtasa_cj", "[GTA:SA] CJ"},        // 7..9: GTA, three tags in one section
        {"prefab_gta4", "[GTA:IV] Niko"},
        {"prefab_michael", "[GTA:V] Michael"},
        {"prefab_gh3_axel", "[GH3] Axel"},         // 10: Guitar Hero
        {"prefab_gha_joep", "[GHA] Joe Perry"},    // 11: Guitar Hero
        {"prefab_ghwt_ozzy", "[GHWT] Ozzy"},       // 12: Guitar Hero
        {"prefab_ghm_james", "[GHM] James Hetfield"}, // 13: Guitar Hero
        {"prefab_ghvh_eddie", "[GHVH] Eddie Van Halen"}, // 14: Guitar Hero
        {"prefab_gh5_cash", "[GH5] Johnny Cash"},  // 15: Guitar Hero
        {"prefab_ghwor_axel", "[GHWoR] Axel"},     // 16: Guitar Hero
        {"prefab_bh_taylor", "[BH] Taylor Swift"}, // 17..19: Band Hero (3 -> own section)
        {"prefab_bh_adam", "[BH] Adam Levine"},
        {"prefab_bh_gwen", "[BH] Gwen Stefani"},
        {"prefab_untagged", "Someone"},            // 20: Other
        {"prefab_bl_eddie", "[BL] Eddie Riggs"},   // 21: Brütal Legend, one is enough (fixed)
    };
    const std::vector<Section> sections = Sections(characters, DefaultSectionRules());
    CHECK(Titles(sections) == std::vector<std::string>{"Rock Band 3", "Rock Band 1 & 2", "Guitar Hero",
                                                       "Br\xC3\xBCtal Legend", "Fortnite", "Band Hero",
                                                       "Grand Theft Auto", "Pok\xC3\xA9mon", "Other"});
    CHECK(sections[2].members == std::vector<size_t>{10, 11, 12, 13, 14, 15, 16});
    CHECK(sections[3].members == std::vector<size_t>{21});
    CHECK(sections[5].members == std::vector<size_t>{17, 18, 19});
    CHECK(sections[6].members == std::vector<size_t>{7, 8, 9});
    CHECK(sections[7].members == std::vector<size_t>{4, 5, 6});
    // in the order given
    CHECK(sections[8].members == std::vector<size_t>{0, 20});
}

TEST_CASE("section rules from a file") {
    const auto rules = ParseSectionRules(R"({"version": 1, "min_section_size": 1, "other": "Misc",
        "sections": [{"title": "Mine", "prefixes": ["prefab_my_"]}, {"title": ""}],
        "tag_titles": {"FN": "Fortnite!"}})");
    REQUIRE(rules);
    REQUIRE(rules->fixed.size() == 1);
    CHECK(rules->fixed[0].title == "Mine");
    const std::vector<Section> sections =
        Sections({{"prefab_my_a", "[FN] A"}, {"prefab_fn_b", "[FN] B"}, {"prefab_c", "[Solo] C"}, {"prefab_d", "D"}},
                 *rules);
    // the prefix wins over the tag; a section of one is kept
    CHECK(Titles(sections) == std::vector<std::string>{"Mine", "Fortnite!", "Solo", "Misc"});
    CHECK_FALSE(ParseSectionRules("{\"version\": 2}"));
    CHECK_FALSE(ParseSectionRules("not json"));
}

TEST_CASE("the list in sections, with Recent and Favorites on top") {
    const std::vector<GameRow> rows = {
        {GameRow::kLead, "none", ""},                      // 0
        {GameRow::kOwnHeader, "char_header", ""},          // 1
        {GameRow::kOwn, "Mine", "Mine", false},            // 2
        {GameRow::kOtherHeader, "char_prefab", ""},        // 3
        {GameRow::kPrefab, "prefab_fn_axo", "[FN] Axo", true},       // 4: current, listed first
        {GameRow::kPrefab, "prefab_male01", "Male 1"},               // 5
        {GameRow::kPrefab, "prefab_fn_axo", "[FN] Axo"},             // 6: again
        {GameRow::kPrefab, "prefab_x", "[Solo] X"},                  // 7
    };
    const std::vector<ListRow> list =
        ArrangeCharacterList(rows, {"prefab_x", "prefab_fn_axo", "gone"}, {"prefab_male01"}, DefaultSectionRules(), true);
    CHECK(Describe(list, rows) == std::vector<std::string>{
                                      "none",
                                      "# Recent", "prefab_fn_axo*", "prefab_x",
                                      "# Favorites", "prefab_male01",
                                      "# own", "Mine",
                                      "# Rock Band 3", "prefab_male01",
                                      "# Fortnite", "prefab_fn_axo",
                                      "# Other", "prefab_x",
                                  });
}

TEST_CASE("no Recent in the stand-ins' list, and none without picks") {
    const std::vector<GameRow> rows = {{GameRow::kLead, "none", ""}, {GameRow::kPrefab, "prefab_a", "A"}};
    CHECK(Describe(ArrangeCharacterList(rows, {"prefab_a"}, {}, DefaultSectionRules(), false), rows) ==
          std::vector<std::string>{"none", "# Other", "prefab_a"});
    CHECK(Describe(ArrangeCharacterList(rows, {}, {}, DefaultSectionRules(), true), rows) ==
          std::vector<std::string>{"none", "# Other", "prefab_a"});
}

TEST_CASE("Recent keeps five, newest first, without repeats") {
    std::vector<std::string> list;
    for (const char* name : {"a", "b", "c", "a", "d", "e", "f"}) list = PushRecent(list, name);
    CHECK(list == std::vector<std::string>{"f", "e", "d", "a", "c"});
    CHECK(PushRecent(list, "") == list);
    const RecentCharacters recent = {{"Player \"1\"", {"prefab_a", "prefab_b"}}, {"P2", {"x"}}};
    CHECK(ParseRecentCharacters(FormatRecentCharacters(recent)) == recent);
    CHECK(ParseRecentCharacters("{\"version\": 3}").empty());
}

TEST_CASE("favorites keep stock characters, sorted and once") {
    CHECK(SplitFavoriteCharacters(" b ;prefab_male01;b;;") == std::vector<std::string>{"b", "prefab_male01"});
    CHECK(ToggleFavoriteCharacter("prefab_b", "prefab_male01") == "prefab_b;prefab_male01");
    CHECK(ToggleFavoriteCharacter("prefab_b;prefab_male01", "prefab_b") == "prefab_male01");
}
