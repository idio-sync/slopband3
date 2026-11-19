// Checks the classic clothes list (src/Game/classic_clothes_model.h).

#include <ostream>  // doctest prints std::string with it
#include <doctest/doctest.h>
#include <string>
#include "src/Game/classic_clothes_model.h"

using namespace band3::classic_clothes;

TEST_CASE("classic clothes: a line is an item") {
    auto it = ParseLine("baseballtee_chicagonight\tfemale\ttorso\tboutique_tshirts\tChicago Nightlife Tee\tA tee.");
    REQUIRE(it);
    CHECK(it->item == "baseballtee_chicagonight");
    CHECK(it->gender == "female");
    CHECK(it->type == "torso");
    CHECK(it->boutique == "boutique_tshirts");
    CHECK(it->name == "Chicago Nightlife Tee");
    CHECK(it->description == "A tee.");
    CHECK(Folder(*it) == "char/main/torso/female/gen");
    CHECK(FileName(*it) == "baseballtee_chicagonight.milo_xbox");
    CHECK(Script(*it) ==
          "{unless {find_exists $syscfg assets baseballtee_chicagonight} {push_back {find $syscfg assets} "
          "(baseballtee_chicagonight (gender female) (type torso) (boutique boutique_tshirts))}}");
}

TEST_CASE("classic clothes: the description is optional, CRLF is fine") {
    auto it = ParseLine("tanktop_x\tmale\ttorso\tboutique_scrapper\tX Tank\r");
    REQUIRE(it);
    CHECK(it->name == "X Tank");
    CHECK(it->description.empty());
}

TEST_CASE("classic clothes: hats and bandanas live with hair and facial hair, without a boutique") {
    auto it = ParseLine("female_bandana_glam\tfemale\tbandana\t-\tGlam Bandana");
    REQUIRE(it);
    CHECK(it->boutique.empty());
    CHECK(Folder(*it) == "char/main/facehair/female/gen");
    CHECK(Script(*it) ==
          "{unless {find_exists $syscfg assets female_bandana_glam} {push_back {find $syscfg assets} "
          "(female_bandana_glam (gender female) (type bandana))}}");
    auto hat = ParseLine("male_hat_x\tmale\that\t-\tX");
    REQUIRE(hat);
    CHECK(Folder(*hat) == "char/main/hair/male/gen");
    CHECK_FALSE(ParseLine("x\tmale\ttorso\t\tX"));
}

TEST_CASE("classic clothes: lines that could inject script or paths are refused") {
    CHECK_FALSE(ParseLine("a/../../male/x\tmale\ttorso\tboutique_x\tX"));
    CHECK_FALSE(ParseLine("x) (y\tmale\ttorso\tboutique_x\tX"));
    CHECK_FALSE(ParseLine("Upper\tmale\ttorso\tboutique_x\tX"));
    CHECK_FALSE(ParseLine("x\tother\ttorso\tboutique_x\tX"));
    CHECK_FALSE(ParseLine("x\tmale\thead\tboutique_x\tX"));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tshop_x\tX"));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tboutique_x}\tX"));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tboutique_x\t"));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tboutique_x\tSay \"hi\""));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tboutique_x"));
    CHECK_FALSE(ParseLine("x\tmale\ttorso\tboutique_x\tX\tY\tZ"));
    CHECK_FALSE(ParseLine(std::string(65, 'a') + "\tmale\ttorso\tboutique_x\tX"));
}

TEST_CASE("classic clothes: a list skips comments and blanks, keeps the first of a name") {
    const auto p = Parse(
        "# item\tgender\ttype\tboutique\tname\n"
        "\n"
        "a_one\tmale\ttorso\tboutique_tshirts\tOne\n"
        "not a line\n"
        "a_one\tfemale\ttorso\tboutique_tshirts\tOne again\n"
        "b_two\tfemale\thair\tboutique_thatstore\tTwo");
    REQUIRE(p.items.size() == 2);
    CHECK(p.items[0].item == "a_one");
    CHECK(p.items[0].gender == "male");
    CHECK(p.items[1].item == "b_two");
    CHECK(p.bad_lines == 1);
    CHECK(Parse("").items.empty());
    CHECK(Parse("\n\n").bad_lines == 0);
}
