// Checks the launcher hub's model (src/Launcher/ui/hub_model.h): its menu
// with the game found and missing, and the status card's facts read from the
// game data and the user data: Deluxe's version, the last song played, and
// the icon each instrument shows as.

#include <doctest/doctest.h>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>
#include "src/Content/game_version.h"
#include "src/Launcher/ui/hub_model.h"

using namespace band3::launcher::ui;

namespace {

void Put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; i++) out.push_back(uint8_t(v >> (8 * i)));
}

// a decrypted .dtb's bytes around a key and its string node, as dx_version.dtb has them
std::vector<uint8_t> Dtb(std::string_view key, std::string_view value) {
    std::vector<uint8_t> out = {0x01, 0x02, 0x00, 0x00};
    Put32(out, 0x05);  // a symbol node
    Put32(out, uint32_t(key.size()));
    out.insert(out.end(), key.begin(), key.end());
    Put32(out, 0x12);  // a string node
    Put32(out, uint32_t(value.size()));
    out.insert(out.end(), value.begin(), value.end());
    out.push_back(0x00);
    return out;
}

}

TEST_CASE("the hub's menu starts with Play, or with finding the game when it's missing") {
    const auto found = HubMenu(true);
    REQUIRE(found.size() == 6);
    CHECK(found[0].item == HubItem::kPlay);
    CHECK(found[0].enabled);
    CHECK(found[4].item == HubItem::kReportBug);
    CHECK(found[5].item == HubItem::kQuit);
    const auto missing = HubMenu(false);
    REQUIRE(missing.size() == 7);
    CHECK(missing[0].item == HubItem::kFindGame);
    CHECK(missing[1].item == HubItem::kPlay);
    CHECK_FALSE(missing[1].enabled);
    CHECK(HubItemName(HubItem::kTestControllers) == "Test Controllers");
    CHECK(HubItemName(HubItem::kFindGame) == "Set Up Rock Band 3");
}

TEST_CASE("Get update shows above Report a Bug and Quit only while a newer nightly is out") {
    const auto menu = HubMenu(true, UpdateOffer::kPage);
    REQUIRE(menu.size() == 7);
    CHECK(menu[4].item == HubItem::kGetUpdate);
    CHECK(menu[5].item == HubItem::kReportBug);
    CHECK(menu[6].item == HubItem::kQuit);
    for (const bool found : {true, false}) {
        for (const HubEntry& e : HubMenu(found)) {
            CHECK(e.item != HubItem::kGetUpdate);
            CHECK(e.item != HubItem::kUpdateNow);
            CHECK(e.item != HubItem::kOpenReleasePage);
        }
    }
    CHECK(HubItemName(HubItem::kGetUpdate) == "Get update");
    CHECK(HubItemName(HubItem::kReportBug) == "Report a Bug");
}

TEST_CASE("a nightly that can install itself offers Update now, then its page") {
    const auto menu = HubMenu(true, UpdateOffer::kInstall);
    REQUIRE(menu.size() == 8);
    CHECK(menu[4].item == HubItem::kUpdateNow);
    CHECK(menu[5].item == HubItem::kOpenReleasePage);
    CHECK(menu[6].item == HubItem::kReportBug);
    CHECK(menu[7].item == HubItem::kQuit);
    for (const HubEntry& e : menu) CHECK(e.item != HubItem::kGetUpdate);
    // with Find Rock Band 3 too
    const auto missing = HubMenu(false, UpdateOffer::kInstall);
    REQUIRE(missing.size() == 9);
    CHECK(missing[5].item == HubItem::kUpdateNow);
    CHECK(HubItemName(HubItem::kUpdateNow) == "Update now");
    CHECK(HubItemName(HubItem::kOpenReleasePage) == "Open release page");
}

TEST_CASE("Update now needs every fact; otherwise the hub says which fails") {
    const InstallFacts all{.confirmed = true,
                           .asset = true,
                           .may_install = true,
                           .named_right = true,
                           .only_instance = true,
                           .writable = true};
    CHECK(WhyNoInstall(all).empty());
    auto without = [&](bool InstallFacts::*fact) {
        InstallFacts facts = all;
        facts.*fact = false;
        return WhyNoInstall(facts);
    };
    CHECK(without(&InstallFacts::confirmed) ==
          "GitHub couldn't confirm it's newer than this build, so it isn't installed from here.");
    CHECK(without(&InstallFacts::asset) ==
          "GitHub lists no checksum for its download, so it isn't installed from here.");
    CHECK(without(&InstallFacts::may_install) ==
          "This build is for processors without AVX2, and that one needs AVX2.");
    CHECK(without(&InstallFacts::named_right) == "band3 was renamed, so it can't update itself.");
    CHECK(without(&InstallFacts::only_instance) == "Another band3 is running from this folder.");
    CHECK(without(&InstallFacts::writable) == "band3's folder can't be written to, so it can't update itself.");
    // the first that fails: what's out of the player's hands, then what they
    // can fix, the folder last (trying it makes update/)
    InstallFacts two = all;
    two.confirmed = false;
    two.writable = false;
    CHECK(WhyNoInstall(two) == without(&InstallFacts::confirmed));
    two = all;
    two.named_right = false;
    two.only_instance = false;
    CHECK(WhyNoInstall(two) == without(&InstallFacts::named_right));
    two = all;
    two.only_instance = false;
    two.writable = false;
    CHECK(WhyNoInstall(two) == without(&InstallFacts::only_instance));
    CHECK(WhyNoInstall({}) == without(&InstallFacts::confirmed));
}

TEST_CASE("Play is greyed while an update that was cut off couldn't be undone") {
    const auto menu = HubMenu(true, UpdateOffer::kNone, false);
    REQUIRE(menu[0].item == HubItem::kPlay);
    CHECK_FALSE(menu[0].enabled);
    CHECK(HubMenu(true, UpdateOffer::kNone, true)[0].enabled);
    const auto missing = HubMenu(false, UpdateOffer::kNone, true);
    CHECK_FALSE(missing[1].enabled);
}

TEST_CASE("the update box counts the download in tenths of a megabyte, rounded down") {
    CHECK(DownloadingLine("2026-11-17", 0, 34'512'345) == "Downloading the 2026-11-17 nightly: 34.5 MB");
    CHECK(DownloadingLine("2026-11-17", 12'399'999, 34'512'345) ==
          "Downloading the 2026-11-17 nightly: 12.3 of 34.5 MB");
    // never all of it before it is
    CHECK(DownloadingLine("2026-11-17", 34'499'999, 34'500'000) ==
          "Downloading the 2026-11-17 nightly: 34.4 of 34.5 MB");
    // a reply longer than its asset said
    CHECK(DownloadingLine("2026-11-17", 2'000'000, 1'000'000) == "Downloading the 2026-11-17 nightly: 2.0 of 2.0 MB");
    CHECK(DownloadingLine("2026-11-17", 50'000, 900'000) == "Downloading the 2026-11-17 nightly: 0.0 of 0.9 MB");
}

TEST_CASE("an update's reason reads as a sentence in a box") {
    CHECK(AsSentence("the download was cancelled") == "The download was cancelled.");
    CHECK(AsSentence("band3.exe is in use. ") == "Band3.exe is in use.");
    CHECK(AsSentence("done?") == "Done?");
    CHECK(AsSentence("") == "");
}

TEST_CASE("Deluxe's version is read from its dx_version file") {
    using band3::content::DeluxeVersion;
    CHECK(DeluxeVersion(Dtb("rb3dx_version", "r1736+84a0b08")) == "r1736");
    // the whole string where there's no commit after it
    CHECK(DeluxeVersion(Dtb("rb3dx_version", "1.1.6")) == "1.1.6");
    CHECK_FALSE(DeluxeVersion(Dtb("something_else", "r1")));
    CHECK_FALSE(DeluxeVersion({}));
    // a length running past the end isn't read
    std::vector<uint8_t> torn = Dtb("rb3dx_version", "r1736");
    torn.resize(torn.size() - 4);
    CHECK_FALSE(DeluxeVersion(torn));
}

TEST_CASE("Deluxe's commit is read from beside its version") {
    using band3::content::DeluxeBuildOf;
    const auto commit = [](const std::string& version) {
        const auto build = DeluxeBuildOf(Dtb("rb3dx_version", version));
        REQUIRE(build);
        CHECK(build->version == "r1736");
        return build->commit;
    };
    CHECK(commit("r1736+84a0b08") == "84a0b08");
    CHECK(commit("r1736") == "");
    CHECK(commit("r1736+") == "");
    // built from changed files, or nothing GitHub could be asked about
    CHECK(commit("r1736+84a0b08-dirty") == "");
    CHECK(commit("r1736+../../x") == "");
    CHECK(commit("r1736+abc") == "");
}

TEST_CASE("the last song played is the history's last line that reads") {
    const std::string tail =
        "{\"v\":1,\"t\":100,\"shortname\":\"a\",\"song_id\":1,\"title\":\"First\",\"artist\":\"One\","
        "\"part\":\"guitar\",\"diff\":3,\"score\":1,\"stars\":5,\"pct\":90,\"streak\":1,\"od_deploys\":0,"
        "\"band_size\":1,\"speed\":100,\"modifiers\":[]}\n"
        "{\"v\":1,\"t\":200,\"shortname\":\"b\",\"song_id\":2,\"title\":\"20th Century Boy\","
        "\"artist\":\"T. Rex\",\"part\":\"drum\",\"diff\":3,\"score\":1,\"stars\":4,\"pct\":80,"
        "\"streak\":1,\"od_deploys\":0,\"band_size\":1,\"speed\":100,\"modifiers\":[]}\n"
        "{\"v\":1,\"t\":300,\"title\":\"torn";
    const auto last = LastPlayed(tail);
    REQUIRE(last);
    CHECK(last->title == "20th Century Boy");
    CHECK(last->artist == "T. Rex");
    CHECK_FALSE(LastPlayed(""));
    CHECK_FALSE(LastPlayed("not json\n"));
}

TEST_CASE("each controller shows as its instrument's icon") {
    // the 4x4 sheet: bass, guitar, drums, keys; then the pro ones; the mics
    CHECK(IconFor(6) == IconCell{1, 0});   // a guitar
    CHECK(IconFor(8) == IconCell{2, 0});   // drums
    CHECK(IconFor(15) == IconCell{3, 0});  // a keytar
    CHECK(IconFor(25) == IconCell{1, 1});  // a pro guitar
    // a gamepad has none of its own
    CHECK_FALSE(IconFor(1));
    CHECK(kVocalsIcon == IconCell{0, 2});
}

TEST_CASE("a path too long for its line keeps its drive and its last folders") {
    // one unit per character
    const auto width = [](std::string_view s) { return float(s.size()); };
    const std::string ellipsis = "\xE2\x80\xA6";
    // what fits stays whole
    CHECK(ShortPath(R"(C:\Games\RB3)", 40, width) == R"(C:\Games\RB3)");
    // the middle goes, whole folders at a time
    CHECK(ShortPath(R"(C:\Users\someone\Git\band3\assets)", 22, width) ==
          "C:\\" + ellipsis + R"(\band3\assets)");
    // the last folder alone, cut, when even it doesn't fit
    CHECK(ShortPath(R"(C:\Users\a_very_long_folder_name)", 10, width).size() <= 10 + ellipsis.size());
    // forward slashes too
    CHECK(ShortPath("/home/deck/games/rb3", 14, width) == "/" + ellipsis + "/games/rb3");
}
TEST_CASE("counts read with thousands separators") {
    CHECK(Thousands(0) == "0");
    CHECK(Thousands(999) == "999");
    CHECK(Thousands(1612) == "1,612");
    CHECK(Thousands(40000) == "40,000");
    CHECK(Thousands(1234567) == "1,234,567");
}
