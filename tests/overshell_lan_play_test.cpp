// Checks where the overshell's LAN Play goes (src/Game/overshell_lan_play.cpp):
// right below Play Online, or below Online Options once the game is online,
// only while LAN Play runs, never twice; its label, and its request.

#include <doctest/doctest.h>
#include <ostream>
#include <string_view>
#include <vector>
#include "src/Game/overshell_lan_play.h"
#include "src/Game/overshell_pc_menu.h"

using namespace band3::overshell_lan_play;

namespace {

using Entries = std::vector<std::string_view>;

// Rock Band 3 Deluxe's options in a menu, as its setup_options_list builds
// them: offline, then online (Online Options in Play Online's place)
const Entries kOffline = {"overshell_return", "overshell_register_online",
                          "overshell_change_character", "overshell_game_options",
                          "overshell_leave"};
const Entries kOnline = {"overshell_return", "overshell_online_options",
                         "overshell_change_character", "overshell_game_options",
                         "overshell_leave"};

}  // namespace

TEST_CASE("LAN Play goes right below Play Online") {
    CHECK(LanPlayIndex(kOffline, true) == 2u);
    // Deluxe's tokens for GoCentral or Liveless (go_) and Xbox LIVE (live_)
    for (std::string_view play_online : {"go_overshell_register_online", "live_overshell_register_online"}) {
        Entries entries = kOffline;
        entries[1] = play_online;
        CHECK(LanPlayIndex(entries, true) == 2u);
    }
}

TEST_CASE("online, LAN Play goes below Online Options") {
    CHECK(LanPlayIndex(kOnline, true) == 2u);
    for (std::string_view options : {"go_overshell_online_options", "live_overshell_online_options"}) {
        Entries entries = kOnline;
        entries[1] = options;
        CHECK(LanPlayIndex(entries, true) == 2u);
    }
    // wherever it is in the list
    const Entries last = {"overshell_return", "overshell_game_options", "overshell_online_options"};
    CHECK(LanPlayIndex(last, true) == 3u);
}

TEST_CASE("LAN Play isn't added without Play Online or Online Options") {
    // practice, and a song's options
    const Entries practice = {"overshell_practice_new_section", "overshell_game_options", ""};
    CHECK_FALSE(LanPlayIndex(practice, true).has_value());
    const Entries in_song = {"overshell_restart", "overshell_change_diff", "overshell_game_options",
                             "overshell_quit", "overshell_leave"};
    CHECK_FALSE(LanPlayIndex(in_song, true).has_value());
    CHECK_FALSE(LanPlayIndex(Entries{}, true).has_value());
    // the token's denial text isn't the entry
    const Entries denial = {"overshell_return", "overshell_register_online_denial_auto_vocals"};
    CHECK_FALSE(LanPlayIndex(denial, true).has_value());
}

TEST_CASE("LAN Play goes in once") {
    Entries with = kOffline;
    with.insert(with.begin() + 2, kLanPlay);
    CHECK_FALSE(LanPlayIndex(with, true).has_value());
    // after PC Menu went in too
    with.insert(with.begin() + 5, band3::overshell::kPcMenu);
    CHECK_FALSE(LanPlayIndex(with, true).has_value());
}

TEST_CASE("LAN Play isn't added while LAN Play isn't running") {
    CHECK_FALSE(LanPlayIndex(kOffline, false).has_value());
    CHECK_FALSE(LanPlayIndex(kOnline, false).has_value());
}

TEST_CASE("LAN Play's label") {
    CHECK(std::string_view(FallbackName("overshell_band3_lan_play")) == "LAN Play");
    CHECK(FallbackName("overshell_band3_pc_menu") == nullptr);
    CHECK(FallbackName("overshell_register_online") == nullptr);
    CHECK(FallbackName("") == nullptr);
}

TEST_CASE("LAN Play on its own isn't one of the overshell's entries") {
    using band3::overshell::IsOvershellOptions;
    CHECK_FALSE(IsOvershellOptions("options.lst", Entries{kLanPlay}));
    CHECK_FALSE(IsOvershellOptions("options.lst", Entries{kLanPlay, band3::overshell::kPcMenu}));
    CHECK(IsOvershellOptions("options.lst", kOnline));
}

TEST_CASE("a LAN Play request is taken once") {
    CHECK_FALSE(LanPlayRequested());
    RequestLanPlay();
    CHECK(LanPlayRequested());
    CHECK_FALSE(LanPlayRequested());
}
