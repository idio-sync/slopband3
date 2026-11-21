// Checks where the overshell's PC Menu goes (src/Game/overshell_pc_menu.cpp):
// only in a player's overshell options, above Leave or last, never twice.

#include <doctest/doctest.h>
#include <ostream>
#include <string_view>
#include <vector>
#include "src/Game/overshell_pc_menu.h"

using namespace band3::overshell;

namespace {

using Entries = std::vector<std::string_view>;

// Rock Band 3 Deluxe's options in a menu, as its setup_options_list builds them
const Entries kMenuOptions = {"overshell_return", "overshell_register_online",
                              "overshell_change_character", "overshell_game_options",
                              "overshell_leave"};

}  // namespace

TEST_CASE("PC Menu goes in the overshell's options only") {
    CHECK(IsOvershellOptions("options.lst", kMenuOptions));
    // another screen's list of the same name
    CHECK_FALSE(IsOvershellOptions("options.lst", Entries{"options_audio", "options_video"}));
    // the overshell's other lists
    CHECK_FALSE(IsOvershellOptions("online_options.lst", kMenuOptions));
    CHECK_FALSE(IsOvershellOptions("options_end_game.lst", Entries{"overshell_skip_song"}));
    CHECK_FALSE(IsOvershellOptions("options.lst", Entries{}));
    // PC Menu on its own isn't one of the overshell's entries
    CHECK_FALSE(IsOvershellOptions("options.lst", Entries{kPcMenu}));
}

TEST_CASE("PC Menu goes above Leave") {
    CHECK(PcMenuIndex(kMenuOptions) == 4u);
    // in a song: Deluxe's update_in_game_options, with Quit above Leave
    const Entries in_song = {"overshell_restart", "overshell_change_diff", "overshell_game_options",
                             "overshell_quit", "overshell_leave"};
    CHECK(PcMenuIndex(in_song) == 4u);
}

TEST_CASE("PC Menu goes last where there's no Leave") {
    // practice mode has no Leave
    const Entries practice = {"overshell_practice_new_section", "overshell_game_options", ""};
    CHECK(PcMenuIndex(practice) == 3u);
    CHECK(PcMenuIndex(Entries{}) == 0u);
}

TEST_CASE("PC Menu goes in once") {
    Entries with = kMenuOptions;
    with.insert(with.begin() + 4, kPcMenu);
    CHECK_FALSE(PcMenuIndex(with).has_value());
}

TEST_CASE("PC Menu's label") {
    CHECK(std::string_view(FallbackName("overshell_band3_pc_menu")) == "PC Menu");
    CHECK(FallbackName("overshell_leave") == nullptr);
}

TEST_CASE("the options list shows what its frame holds") {
    // Start on a menu: 5 rows, the rest scroll
    CHECK(OptionsRows(6, false) == 5);
    // a song's pause, over the track: the scene's 6
    CHECK(OptionsRows(6, true) == 6);
    // a scene asking for fewer keeps its own
    CHECK(OptionsRows(4, false) == 4);
}

TEST_CASE("a PC Menu request is taken once") {
    CHECK_FALSE(PcMenuRequested());
    RequestPcMenu();
    CHECK(PcMenuRequested());
    CHECK_FALSE(PcMenuRequested());
}
