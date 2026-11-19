// Checks which Rock Band 1/2 movie plays in place of Rock Band 3's intro and
// end credits (src/Game/imported_movies_model.h).

#include <ostream>  // doctest prints std::string_view with it
#include <doctest/doctest.h>
#include "src/Game/imported_movies_model.h"

using namespace band3::imported_movies;

namespace {

auto All = [](std::string_view) { return true; };
auto None = [](std::string_view) { return false; };
auto Rb2Only = [](std::string_view f) { return f.substr(0, 4) == "rb2/"; };

}  // namespace

TEST_CASE("the movies the settings cover") {
    CHECK(SlotOf("rb3_intro_cinematic.bik") == Slot::kIntro);
    CHECK(SlotOf("DX_INTRO_MOVIE.bik") == Slot::kIntro);
    CHECK(SlotOf("dx_intro_movie_wii.bik") == Slot::kIntro);
    CHECK(SlotOf("rb3_end_credits.bik") == Slot::kCredits);
    CHECK(SlotOf("../ui/trainers/videos/guitartutorial01.bik") == Slot::kNone);
    CHECK(SlotOf("rb2/rb2_cinematic.bik") == Slot::kNone);
}

TEST_CASE("the old games' files") {
    CHECK(OldFile(Slot::kIntro, "rb1") == "rb1/rb_cinematic.bik");
    CHECK(OldFile(Slot::kIntro, "rb2") == "rb2/rb2_cinematic.bik");
    CHECK(OldFile(Slot::kCredits, "rb1") == "rb1/rb_endcredits.bik");
    CHECK(OldFile(Slot::kCredits, "rb2") == "rb2/rb2_endcredits.bik");
    CHECK(OldFile(Slot::kNone, "rb2").empty());
    CHECK(OldFile(Slot::kIntro, "rb3").empty());
}

TEST_CASE("one game's movie, when it's there") {
    CHECK(Pick(Slot::kIntro, "rb2", All, 0) == "rb2/rb2_cinematic.bik");
    CHECK(Pick(Slot::kCredits, "rb1", All, 0) == "rb1/rb_endcredits.bik");
    CHECK(Pick(Slot::kIntro, "rb1", Rb2Only, 0).empty());
    CHECK(Pick(Slot::kIntro, "rb2", None, 0).empty());
}

TEST_CASE("the game's movie") {
    CHECK(Pick(Slot::kIntro, "game", All, 0.9).empty());
    CHECK(Pick(Slot::kIntro, "", All, 0.9).empty());
    CHECK(Pick(Slot::kIntro, "nonsense", All, 0.9).empty());
    CHECK(Pick(Slot::kNone, "rb2", All, 0.9).empty());
}

TEST_CASE("random picks among the game's and those there") {
    CHECK(Pick(Slot::kIntro, "random", All, 0.1).empty());
    CHECK(Pick(Slot::kIntro, "random", All, 0.5) == "rb2/rb2_cinematic.bik");
    CHECK(Pick(Slot::kIntro, "random", All, 0.9) == "rb1/rb_cinematic.bik");
    CHECK(Pick(Slot::kCredits, "random", Rb2Only, 0.9) == "rb2/rb2_endcredits.bik");
    CHECK(Pick(Slot::kCredits, "random", None, 0.9).empty());
    CHECK(Pick(Slot::kCredits, "random", All, 1.0) == "rb1/rb_endcredits.bik");
}
