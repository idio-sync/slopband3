// Checks the list of characters a player can hide (src/Content/character_list.cpp).

#include <doctest/doctest.h>
#include <set>
#include <string>
#include <vector>
#include "src/Content/character_list.h"

using namespace band3::content;

TEST_CASE("the character list survives its file") {
    const std::vector<ListedCharacter> list = {{"prefab_fn_fry", "Fry", "deluxe"},
                                               {"prefab_mine", "\"Mine\"", "custom"}};
    const std::vector<ListedCharacter> read = ParseCharacterList(FormatCharacterList(list));
    REQUIRE(read.size() == 2);
    CHECK(read[0].name == "prefab_fn_fry");
    CHECK(read[0].title == "Fry");
    CHECK(read[0].source == "deluxe");
    CHECK(read[1].title == "\"Mine\"");
    CHECK(read[1].source == "custom");
}

TEST_CASE("a character list that can't be read gives what it can") {
    CHECK(ParseCharacterList("not json").empty());
    CHECK(ParseCharacterList("{\"version\": 2, \"characters\": [{\"name\": \"prefab_a\"}]}").empty());
    const auto read = ParseCharacterList(
        "{\"version\": 1, \"characters\": [{\"title\": \"No name\"}, {\"name\": \"prefab_big_one\"}]}");
    REQUIRE(read.size() == 1);
    // no title of its own: the name, tidied
    CHECK(read[0].title == "Big One");
}

TEST_CASE("stock characters can't be hidden") {
    CHECK(IsStockCharacter("prefab_female01"));
    CHECK(IsStockCharacter("prefab_reggae_female02"));
    CHECK_FALSE(IsStockCharacter("prefab_fn_fry"));
    CHECK(SplitHiddenCharacters("prefab_a;prefab_male01;prefab_b") ==
          std::vector<std::string>{"prefab_a", "prefab_b"});
    CHECK(ToggleHiddenCharacter("prefab_a", "prefab_male01") == "prefab_a");
}

TEST_CASE("hidden characters as the setting holds them") {
    CHECK(SplitHiddenCharacters("").empty());
    CHECK(SplitHiddenCharacters(" ; ;").empty());
    CHECK(SplitHiddenCharacters(" prefab_b ;prefab_a;prefab_b;") ==
          std::vector<std::string>{"prefab_b", "prefab_a"});
    CHECK(JoinHiddenCharacters({"prefab_b", "prefab_a"}) == "prefab_a;prefab_b");
}

TEST_CASE("toggling a character hides it and brings it back") {
    std::string list = ToggleHiddenCharacter("", "prefab_b");
    CHECK(list == "prefab_b");
    list = ToggleHiddenCharacter(list, "prefab_a");
    CHECK(list == "prefab_a;prefab_b");
    list = ToggleHiddenCharacter(list, "prefab_b");
    CHECK(list == "prefab_a");
    CHECK(ToggleHiddenCharacter(list, "prefab_a").empty());
}

TEST_CASE("a character's name made presentable") {
    CHECK(TidyCharacterName("prefab_gtasa_bigsmoke") == "Gtasa Bigsmoke");
    CHECK(TidyCharacterName("prefab_a-b") == "A B");
    CHECK(TidyCharacterName("plain") == "Plain");
    CHECK(CleanCharacterTitle("Rory") == "Rory");
    CHECK(CleanCharacterTitle("\xE2\x80\x8D" "DX: Custom") == "DX: Custom");
    CHECK(CleanCharacterTitle("Caf\xC3\xA9") == "Caf\xC3\xA9");
    // Latin-1, not UTF-8
    CHECK(CleanCharacterTitle("Caf\xE9") == "Caf\xC3\xA9");
    CHECK(CleanCharacterTitle("Caf\xE9 x") == "Caf\xC3\xA9 x");
    CHECK(CleanCharacterTitle(" spaced ") == "spaced");
}

TEST_CASE("the stand-in for a hidden character holds still and spreads out") {
    CHECK(StandInIndex("prefab_a", 0) == 0);
    CHECK(StandInIndex("prefab_a", 1) == 0);
    CHECK(StandInIndex("prefab_a", 50) == StandInIndex("prefab_a", 50));
    std::set<size_t> picked;
    for (int i = 0; i < 100; i++) {
        const size_t at = StandInIndex("prefab_" + std::to_string(i), 10);
        CHECK(at < 10);
        picked.insert(at);
    }
    CHECK(picked.size() > 5);
}
