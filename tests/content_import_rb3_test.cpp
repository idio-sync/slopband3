// Checks which Rock Band 3 Content Import's converter is given
// (src/Content/content_import_rb3.h). tools/content_import/tests/
// test_rb3_copies.py checks the converter's side of it.

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "disc_builder.h"
#include "game_files_builder.h"
#include "src/Content/content_import_rb3.h"

using namespace band3::content;
using band3::content_import::Rb3Args;
using band3::content_import::Rb3Fingerprint;
using game_test::Disc;
using game_test::Files;
using game_test::Tu5;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    explicit TempFolder(const char* name) : path(fs::temp_directory_path() / "band3_content_import_rb3_test" / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void Write(const fs::path& folder, const Files& files) {
    for (const auto& [name, data] : files) disc_test::WriteFile(folder / name, data);
}

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

using Args = std::vector<std::string>;

}  // namespace

TEST_CASE("content import: Rock Band 3's fingerprint is the converter's") {
    // worked out in Python as sources/rb3.py does
    TempFolder folder("fingerprint");
    disc_test::WriteFile(folder.path / "gen/main_xbox.hdr", "main header");
    CHECK(Rb3Fingerprint(*FolderSource(folder.path)) ==
          "c335f15163c58fdd0d938e550154e626b2210623fca4ce9e4f268904ea5d0288");
    disc_test::WriteFile(folder.path / "gen/patch_xbox.hdr", "patch header");
    CHECK(Rb3Fingerprint(*FolderSource(folder.path)) ==
          "83b23213e15bb614373c178699fd8fd28978d08a8a0257d73834af4ea05229e4");
    CHECK(Rb3Fingerprint(*FolderSource(folder.path / "nothing")).empty());
}

TEST_CASE("content import: the converter gets the copy the game plays and the version over it") {
    TempFolder folder("args");
    // a name outside ASCII, which the converter takes as UTF-8
    const fs::path disc = folder.path / fs::path(u8"disc é.iso"), versions = folder.path / "game_versions";
    disc_test::WriteFile(disc, disc_test::Volume(Disc()).bytes());
    const VersionSettings settings{versions, VersionChoice::kAuto};
    CHECK(Rb3Args(OpenGame(disc, settings)) == Args{"--rb3", Utf8(disc)});

    Write(versions / "tu5", Tu5());
    CHECK(Rb3Args(OpenGame(disc, settings)) ==
          Args{"--rb3", Utf8(disc), "--rb3-version", Utf8(versions / "tu5")});
    CHECK(Rb3Args(OpenGame(disc, {versions, VersionChoice::kCopy})) == Args{"--rb3", Utf8(disc)});

    Write(folder.path / "extracted", Disc());
    CHECK(Rb3Args(OpenGame(folder.path / "extracted", settings)) ==
          Args{"--rb3", Utf8(folder.path / "extracted"), "--rb3-version", Utf8(versions / "tu5")});

    CHECK(Rb3Args(OpenGame(folder.path / "nowhere", settings)).empty());
}
