// Checks which imported Rock Band 1/2 venues stand in for Rock Band 3's picks
// (src/Game/imported_venues_model.h).

#include <ostream>  // doctest prints std::string_view with it
#include <doctest/doctest.h>
#include "src/Game/imported_venues_model.h"

using namespace band3::imported_venues;

namespace {

std::vector<Venue> Some() {
    std::vector<Venue> out;
    for (const char* n : {"small_club_07_rb1", "small_club_03_rb2", "small_club_07_rb2",
                          "big_club_05_rb1", "theater_02_rb2", "arena_09_rb2"})
        out.push_back(*Parse(n));
    return out;
}

}  // namespace

TEST_CASE("imported venue names") {
    auto v = Parse("small_club_07_rb1");
    REQUIRE(v);
    CHECK(v->cls == "small_club");
    CHECK(v->game == "rb1");
    CHECK(Parse("theater_11_rb2")->cls == "theater");
    CHECK(Parse("arena_01_rb2")->game == "rb2");
    CHECK_FALSE(Parse("small_club_07"));
    CHECK_FALSE(Parse("small_club_rb1"));
    CHECK_FALSE(Parse("small_club_07_rb3"));
    CHECK_FALSE(Parse("festival_01_rb2"));
    CHECK_FALSE(Parse("theater_01_rb2_x"));
}

TEST_CASE("an imported venue's old set, and which names are imported ones") {
    CHECK(SetPath(*Parse("small_club_07_rb1")) == "rb1/small_club/small_club_07/gen/small_club_07.milo_xbox");
    CHECK(SetPath(*Parse("theater_11_rb2")) == "rb2/theater/theater_11/gen/theater_11.milo_xbox");
    CHECK(LooksImported("arena_09_rb2"));
    CHECK(LooksImported("theater_03"));
    CHECK_FALSE(LooksImported("arena_04"));
    CHECK_FALSE(LooksImported("none"));
}

TEST_CASE("Rock Band 3's own venue classes") {
    CHECK(Rb3Class("small_club_03") == "small_club");
    CHECK(Rb3Class("big_club_15") == "big_club");
    CHECK(Rb3Class("arena_12") == "arena");
    CHECK(Rb3Class("festival_01").empty());
    CHECK(Rb3Class("video_03").empty());
    CHECK(Rb3Class("none").empty());
    CHECK(Rb3Class("small_club_07_rb1").empty());  // already an imported one
    CHECK(Rb3Class("small_club").empty());
}

TEST_CASE("the era setting") {
    CHECK(ParseEra("rb3") == Era::kRb3);
    CHECK(ParseEra("rb2") == Era::kRb2);
    CHECK(ParseEra("rb1") == Era::kRb1);
    CHECK(ParseEra("mixed") == Era::kMixed);
    CHECK(ParseEra("") == Era::kMixed);
}

TEST_CASE("Rock Band 3 only keeps the game's pick") {
    CHECK(Pick("small_club_03", Era::kRb3, Some(), 0.9, 0.9).empty());
}

TEST_CASE("one game's venues of the class") {
    CHECK(Pick("small_club_03", Era::kRb2, Some(), 0, 0) == "small_club_03_rb2");
    CHECK(Pick("small_club_03", Era::kRb2, Some(), 0, 0.99) == "small_club_07_rb2");
    CHECK(Pick("small_club_03", Era::kRb1, Some(), 0, 0.5) == "small_club_07_rb1");
    // no Rock Band 1 arena imported: the game's
    CHECK(Pick("arena_04", Era::kRb1, Some(), 0, 0).empty());
    // theaters stand in for big clubs
    CHECK(Pick("big_club_01", Era::kRb2, Some(), 0, 0) == "theater_02_rb2");
    CHECK(Pick("big_club_01", Era::kRb1, Some(), 0, 0) == "big_club_05_rb1");
}

TEST_CASE("mixed picks a game first, then a venue") {
    // small clubs: Rock Band 3, 2 and 1 each a third
    CHECK(Pick("small_club_03", Era::kMixed, Some(), 0.1, 0.9).empty());
    CHECK(Pick("small_club_03", Era::kMixed, Some(), 0.5, 0.9) == "small_club_07_rb2");
    CHECK(Pick("small_club_03", Era::kMixed, Some(), 0.9, 0.9) == "small_club_07_rb1");
    // arenas: only Rock Band 3 and 2
    CHECK(Pick("arena_04", Era::kMixed, Some(), 0.4, 0).empty());
    CHECK(Pick("arena_04", Era::kMixed, Some(), 0.6, 0) == "arena_09_rb2");
}

TEST_CASE("nothing imported, or not a class the game picked") {
    CHECK(Pick("small_club_03", Era::kMixed, {}, 0.9, 0.9).empty());
    CHECK(Pick("small_club_03", Era::kRb2, {}, 0.9, 0.9).empty());
    CHECK(Pick("festival_01", Era::kMixed, Some(), 0.9, 0.9).empty());
    CHECK(Pick("video_02", Era::kRb2, Some(), 0.9, 0.9).empty());
    CHECK(Pick("none", Era::kRb1, Some(), 0.9, 0.9).empty());
    CHECK(Pick("small_club_07_rb1", Era::kRb2, Some(), 0.9, 0.9).empty());
}

TEST_CASE("forced venue groups") {
    CHECK(IsGroup("theater"));
    CHECK(IsGroup("rb1"));
    CHECK_FALSE(IsGroup("arena"));
    CHECK(Group(Some(), "theater") == std::vector<std::string>{"theater_02_rb2"});
    CHECK(Group(Some(), "rb1") ==
          std::vector<std::string>{"small_club_07_rb1", "big_club_05_rb1"});
    CHECK(Group(Some(), "rb2").size() == 4);
    CHECK(Group({}, "rb2").empty());
}

TEST_CASE("rolls at the ends") {
    CHECK(Index(0, 3) == 0);
    CHECK(Index(0.999999, 3) == 2);
    CHECK(Index(1.0, 3) == 2);
    CHECK(Index(-1, 3) == 0);
}
