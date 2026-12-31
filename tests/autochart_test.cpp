// Checks telling Autochart's songs by their charter credit and the robot icon
// they show in the Music Library (src/Content/autochart.h).

#include <doctest/doctest.h>
#include <cstdint>
#include <filesystem>
#include "src/Content/autochart.h"
#include "src/Net/album_art.h"

using namespace band3::content::autochart;
namespace fs = std::filesystem;

TEST_CASE("Autochart's songs are told by their charter credit") {
    CHECK(CreditsAutochart("Autochart"));
    CHECK(CreditsAutochart(" autochart "));
    CHECK(CreditsAutochart("Autochart (AI-generated)"));
    CHECK(CreditsAutochart("Someone; Autochart"));
    CHECK(CreditsAutochart("Autochart;Someone"));
    CHECK_FALSE(CreditsAutochart(""));
    CHECK_FALSE(CreditsAutochart(";"));
    CHECK_FALSE(CreditsAutochart("Someone"));
    CHECK_FALSE(CreditsAutochart("Autocharter"));
    CHECK_FALSE(CreditsAutochart("not Autochart"));
}

TEST_CASE("Autochart's icon is a robot's face") {
    const auto icon = band3::http::DecodeXboxBitmap(IconBitmap());
    REQUIRE(icon);
    REQUIRE(icon->width == 64);
    REQUIRE(icon->height == 64);
    const auto pixel = [&](int x, int y) { return &icon->rgba[(y * 64 + x) * 4]; };
    // the antenna's ball and the ears: red
    for (const auto& [x, y] : {std::pair{32, 8}, {7, 37}, {57, 37}}) {
        CHECK(pixel(x, y)[0] > 200);
        CHECK(pixel(x, y)[2] < 100);
        CHECK(pixel(x, y)[3] == 255);
    }
    // the pupils: blue
    for (const int x : {22, 42}) {
        CHECK(pixel(x, 33)[2] > 180);
        CHECK(pixel(x, 33)[0] < 60);
    }
    // the head between the eyes and the mouth: grey, opaque
    CHECK(pixel(32, 43)[0] > 120);
    CHECK(pixel(32, 43)[3] == 255);
    // around it: clear
    CHECK(pixel(0, 0)[3] == 0);
    CHECK(pixel(63, 63)[3] == 0);
    CHECK(pixel(10, 8)[3] == 0);
}

TEST_CASE("Autochart's icon is written once, to the file the game reads") {
    const fs::path root = fs::temp_directory_path() / "band3_autochart_icon_test";
    fs::remove_all(root);
    REQUIRE(WriteIcon(root));
    const fs::path file = root / "ui" / "band3" / "gen" / "autochart_icon.png_xbox";
    REQUIRE(fs::is_regular_file(file));
    CHECK(fs::file_size(file) == IconBitmap().size());
    CHECK(WriteIcon(root));
    fs::remove_all(root);
}
