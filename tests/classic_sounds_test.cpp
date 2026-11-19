// Checks which sound banks are read from the classic (Rock Band 1/2) copies
// (src/Game/classic_sounds_model.h).

#include <ostream>  // doctest prints std::string_view with it
#include <doctest/doctest.h>
#include "src/Game/classic_sounds_model.h"

using namespace band3::classic_sounds;

namespace {
auto There = [](std::string_view) { return true; };
auto Missing = [](std::string_view) { return false; };
}  // namespace

TEST_CASE("the banks with classic copies") {
    CHECK(ClassicPath("sfx/gen/ingame_bank.milo_xbox") == "sfx/classic/gen/ingame_bank.milo_xbox");
    CHECK(ClassicPath("SFX\\gen\\INGAME_BANK.milo_xbox") == "sfx/classic/gen/ingame_bank.milo_xbox");
    CHECK(ClassicPath("sfx/gen/common_bank.milo_xbox").empty());
    CHECK(ClassicPath("sfx/classic/gen/ingame_bank.milo_xbox").empty());
    CHECK(ClassicPath("songs/x/gen/x.milo_xbox").empty());
}

TEST_CASE("read instead only with the setting on and the file there") {
    CHECK(Alternate("sfx/gen/ingame_bank.milo_xbox", "classic", There) ==
          "sfx/classic/gen/ingame_bank.milo_xbox");
    CHECK(Alternate("sfx/gen/ingame_bank.milo_xbox", "classic", Missing).empty());
    CHECK(Alternate("sfx/gen/ingame_bank.milo_xbox", "rb3", There).empty());
    CHECK(Alternate("sfx/gen/ingame_bank.milo_xbox", "", There).empty());
    CHECK(Alternate("sfx/gen/kit01_bank.milo_xbox", "classic", There).empty());
}
