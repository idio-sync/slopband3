// Checks Dolby Digital coming out of the overshell's System Settings
// (src/Game/av_settings_menu.h).

#include <doctest/doctest.h>
#include <algorithm>
#include <string_view>
#include <vector>
#include "src/Game/av_settings_menu.h"

using namespace band3::av_settings;

TEST_CASE("Dolby Digital is found in System Settings, once") {
    // setup_static_lists, RB3's and Rock Band 3 Deluxe's alike
    std::vector<std::string_view> entries = {"overshell_dolby",       "overshell_bass_boost",
                                             "overshell_overscan",    "overshell_calibration",
                                             "overshell_autosave_enabled", "overshell_audio_options"};
    const auto index = DolbyIndex("options_av_settings.lst", entries);
    REQUIRE(index);
    CHECK(*index == 0);
    // out of the script's array, which the next slot hands over again
    entries.erase(entries.begin() + std::ptrdiff_t(*index));
    CHECK_FALSE(DolbyIndex("options_av_settings.lst", entries));
    // no other list's
    CHECK_FALSE(DolbyIndex("game_options.lst", std::vector<std::string_view>{"overshell_dolby"}));
    CHECK_FALSE(DolbyIndex("options_av_settings.lst", {}));
}

TEST_CASE("The tick boxes' script is one balanced command") {
    const std::string_view script = kTickBoxScript;
    CHECK(script.starts_with("{if "));
    CHECK(std::ranges::count(script, '{') == std::ranges::count(script, '}'));
    CHECK(std::ranges::count(script, '(') == std::ranges::count(script, ')'));
}
