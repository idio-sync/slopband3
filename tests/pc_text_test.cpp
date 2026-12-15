// Checks the game's text reworded for the PC (src/Game/pc_text.h).

#include <doctest/doctest.h>
#include <ostream>
#include <set>
#include <string>
#include <string_view>
#include "src/Game/pc_text.h"

using namespace band3::pc_text;

TEST_CASE("the overshell's online entries say Play Online, whichever Deluxe picks") {
    for (const char* token :
         {"overshell_register_online", "go_overshell_register_online", "live_overshell_register_online"}) {
        CHECK(std::string_view(Text(token)) == "Play Online");
    }
    for (const char* token :
         {"overshell_online_options", "go_overshell_online_options", "live_overshell_online_options"}) {
        CHECK(std::string_view(Text(token)) == "Online Options");
    }
}

TEST_CASE("Deluxe's platform line says PC, with RB3E mode on or off") {
    CHECK(std::string_view(Text("platform_xbox_rb3e")) == "Platform: PC (band3)");
    CHECK(std::string_view(Text("platform_xbox")) == "Platform: PC (band3)");
    // other platforms' lines, which Deluxe never picks on band3
    CHECK(Text("platform_xenia_rb3e") == nullptr);
    CHECK(Text("platform_rpcs3") == nullptr);
}

TEST_CASE("going online without a profile asks for a profile, not Xbox LIVE") {
    CHECK(std::string_view(Text("mm_need_a_profile_net_msg")) == "To play online, sign into a profile.");
    CHECK(std::string_view(Text("overshell_sign_in")) == "Choose Profile");
    CHECK(Text("tour_choose_band_online_no_connection") != nullptr);
    CHECK(Text("error_lost_connection") != nullptr);
}

TEST_CASE("other text is the game's") {
    CHECK(Text("overshell_leave") == nullptr);
    CHECK(Text("overshell_invite_xbox_party") == nullptr);
    CHECK(Text("store_need_to_signin") == nullptr);
    CHECK(Text("mc_manual_save_no_selection") == nullptr);  // storage devices
    CHECK(Text("") == nullptr);
}

TEST_CASE("no replacement speaks of the Xbox 360") {
    for (const auto& replacement : kReplacements) {
        INFO(replacement.token);
        const std::string_view text = replacement.text;
        for (const char* word : {"Xbox", "LIVE", "console", "gamer profile", "Gamertag"}) {
            CHECK(text.find(word) == std::string_view::npos);
        }
    }
}

TEST_CASE("each token is replaced once") {
    std::set<std::string_view> tokens;
    for (const auto& replacement : kReplacements) {
        INFO(replacement.token);
        CHECK(tokens.insert(replacement.token).second);
    }
}

TEST_CASE("format strings keep their arguments, in order") {
    const auto arguments = [](std::string_view token) {
        std::string found;
        const std::string_view text = Text(token);
        for (size_t at = text.find('%'); at != std::string_view::npos; at = text.find('%', at + 2)) {
            found += text.substr(at, 2);
        }
        return found;
    };
    CHECK(arguments("tour_choose_band_online_status_2") == "%s");
    CHECK(arguments("bandinfo_members_online") == "%s%s");
    CHECK(arguments("charcreator_full_profile_fmt") == "%d");
    CHECK(arguments("mc_auto_load_newer_version_fmt") == "%s%d");
    CHECK(arguments("mc_auto_load_obsolete_version_fmt") == "%s%d");
}
