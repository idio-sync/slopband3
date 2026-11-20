// Checks the custom character names file (src/Game/custom_character_names_model.h).

#include <ostream>  // doctest prints std::string with it
#include <doctest/doctest.h>
#include <string>
#include "src/Game/custom_character_names_model.h"

using namespace band3::custom_character_names;

TEST_CASE("custom character names: a line names a character") {
    auto it = ParseLine("prefab_my_singer\tMy Singer");
    REQUIRE(it);
    CHECK(it->first == "prefab_my_singer");
    CHECK(it->second == "My Singer");
    it = ParseLine("prefab_x-2\t  Spaced Out  \r");
    REQUIRE(it);
    CHECK(it->first == "prefab_x-2");
    CHECK(it->second == "Spaced Out");
}

TEST_CASE("custom character names: UTF-8 names are kept") {
    auto it = ParseLine("prefab_jorg\tJ\xC3\xB6rg \xC3\x85ngstr\xC3\xB6m (Outfit 2)");
    REQUIRE(it);
    CHECK(it->second == "J\xC3\xB6rg \xC3\x85ngstr\xC3\xB6m (Outfit 2)");
    CHECK(IsText("\xE2\x80\x94 \xF0\x9F\x8E\xB8"));
}

TEST_CASE("custom character names: bad names and text are refused") {
    CHECK_FALSE(ParseLine("my_singer\tNo prefab_ in it"));
    CHECK_FALSE(ParseLine("prefab_a/../b\tPath"));
    CHECK_FALSE(ParseLine("prefab_a b\tSpace"));
    CHECK_FALSE(ParseLine("prefab_a.milo_xbox\tExtension"));
    CHECK_FALSE(ParseLine(std::string("prefab_") + std::string(57, 'a') + "\tToo long"));
    CHECK(ParseLine(std::string("prefab_") + std::string(56, 'a') + "\tLongest"));
    CHECK_FALSE(ParseLine("prefab_a"));
    CHECK_FALSE(ParseLine("prefab_a\t"));
    CHECK_FALSE(ParseLine("prefab_a\t   "));
    CHECK_FALSE(ParseLine("prefab_a\tSay \"hi\""));
    CHECK_FALSE(ParseLine("prefab_a\t{quit}"));
    CHECK_FALSE(ParseLine("prefab_a\tTab\tin it"));
    CHECK_FALSE(ParseLine("prefab_a\t" + std::string(101, 'x')));
    CHECK(ParseLine("prefab_a\t" + std::string(100, 'x')));
    // not UTF-8: Latin-1, cut short, overlong, a surrogate, a C1 control
    CHECK_FALSE(IsText("J\xF6rg \xC5ngstr\xF6m"));
    CHECK_FALSE(IsText("cut \xC3"));
    CHECK_FALSE(IsText("\xC0\xAF"));
    CHECK_FALSE(IsText("\xE0\x80\xAF"));
    CHECK_FALSE(IsText("\xED\xA0\x80"));
    CHECK_FALSE(IsText("\xC2\x85"));
}

TEST_CASE("custom character names: a file skips comments and blanks, keeps the first of a name") {
    const auto p = Parse(
        "\xEF\xBB\xBF# prefab\tname\r\n"
        "\r\n"
        "prefab_one\tOne\r\n"
        "not a line\r\n"
        "prefab_one\tOne again\r\n"
        "prefab_two\tTwo");
    REQUIRE(p.names.size() == 2);
    CHECK(p.names.at("prefab_one") == "One");
    CHECK(p.names.at("prefab_two") == "Two");
    CHECK(p.bad_lines == 1);
    CHECK(Parse("").names.empty());
    CHECK(Parse("\n\n").bad_lines == 0);
    // a BOM before the first entry
    CHECK(Parse("\xEF\xBB\xBFprefab_a\tA").names.at("prefab_a") == "A");
}

TEST_CASE("custom character names: names.txt and names_*.txt are the names files") {
    CHECK(IsNamesFile("names.txt"));
    CHECK(IsNamesFile("NAMES.TXT"));
    CHECK(IsNamesFile("names_gh2.txt"));
    CHECK(IsNamesFile("Names_GH3.TXT"));
    CHECK(IsNamesFile("names_x.txt"));
    CHECK_FALSE(IsNamesFile("names_.txt"));
    CHECK_FALSE(IsNamesFile("names.txt.bak"));
    CHECK_FALSE(IsNamesFile("names_gh2.txt.old"));
    CHECK_FALSE(IsNamesFile("mynames_gh2.txt"));
    CHECK_FALSE(IsNamesFile("names-gh2.txt"));
    CHECK_FALSE(IsNamesFile("names"));
    CHECK_FALSE(IsNamesFile("prefab_gh2_metal1.milo_xbox"));
}

TEST_CASE("custom character names: names.txt is read first, then names_*.txt by name") {
    const auto order = NamesFilesInOrder(
        {"names_gh3.txt", "readme.txt", "Names_B.txt", "names.txt", "names_gh2.txt", "gen"});
    REQUIRE(order.size() == 4);
    CHECK(order[0] == "names.txt");
    CHECK(order[1] == "Names_B.txt");
    CHECK(order[2] == "names_gh2.txt");
    CHECK(order[3] == "names_gh3.txt");
    CHECK(NamesFilesInOrder({"names_gh2.txt"}).size() == 1);
    CHECK(NamesFilesInOrder({"other.txt"}).empty());
}

TEST_CASE("custom character names: an earlier file's name wins over a later one's") {
    auto all = Parse("prefab_one\tHand-written\nprefab_two\tTwo\n");
    MergeInto(all, Parse("prefab_one\t[GH2] One\nprefab_three\t[GH2] Three\nbad line\n"));
    MergeInto(all, Parse("prefab_four\t[GH3] Four\n"));
    REQUIRE(all.names.size() == 4);
    CHECK(all.names.at("prefab_one") == "Hand-written");
    CHECK(all.names.at("prefab_three") == "[GH2] Three");
    CHECK(all.names.at("prefab_four") == "[GH3] Four");
    CHECK(all.bad_lines == 1);
}
