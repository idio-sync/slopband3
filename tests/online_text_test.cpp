// Checks online play's text without Xbox LIVE (src/Game/online_text.h).

#include <doctest/doctest.h>
#include <ostream>
#include <set>
#include <string_view>
#include "src/Game/online_text.h"

using namespace band3::online_text;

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

TEST_CASE("other text is the game's") {
    CHECK(Text("overshell_leave") == nullptr);
    CHECK(Text("overshell_invite_xbox_party") == nullptr);
    CHECK(Text("store_need_to_signin") == nullptr);
    CHECK(Text("") == nullptr);
}

TEST_CASE("no replacement mentions Xbox LIVE") {
    for (const auto& replacement : kReplacements) {
        INFO(replacement.token);
        CHECK(std::string_view(replacement.text).find("Xbox") == std::string_view::npos);
        CHECK(std::string_view(replacement.text).find("LIVE") == std::string_view::npos);
    }
}

TEST_CASE("each token is replaced once") {
    std::set<std::string_view> tokens;
    for (const auto& replacement : kReplacements) {
        INFO(replacement.token);
        CHECK(tokens.insert(replacement.token).second);
    }
}

TEST_CASE("format strings keep their arguments") {
    CHECK(std::string_view(Text("tour_choose_band_online_status_2")) == "%s players online");
    CHECK(std::string_view(Text("bandinfo_members_online")) == "%s / %s online");
}
