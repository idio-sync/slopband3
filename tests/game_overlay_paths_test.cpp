// Checks how band3 routes a game:\ path on rexglue v0.11
// (src/Content/game_overlay_paths.h): which paths are game:\'s, and whether an
// open goes to the game data, the writes folder, or both.

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "src/Content/game_overlay_paths.h"

using namespace band3::content;

namespace {

constexpr const char* kDevice = "\\Device\\Harddisk0\\Partition1";

std::optional<std::string> Rel(const std::string& path) { return GameRelativePath(path, kDevice); }

}  // namespace

TEST_CASE("game:\\ paths below game:\\, as the writes folder names them") {
    CHECK(Rel("game:\\dx_settings.dta") == "dx_settings.dta");
    CHECK(Rel("GAME:.\\themes\\a.dta") == "themes\\a.dta");
    CHECK(Rel("d:/songs//x") == "songs\\x");
    CHECK(Rel("game:") == "");
    CHECK(Rel("game:\\") == "");
    CHECK(Rel("game:dx_values.dta") == "dx_values.dta");
    CHECK(Rel("\\Device\\Harddisk0\\Partition1\\x") == "x");
    CHECK(Rel("\\device\\harddisk0\\partition1") == "");
    CHECK_FALSE(Rel("cache:\\x").has_value());
    CHECK_FALSE(Rel("\\Device\\Harddisk0\\Partition10\\x").has_value());
    CHECK_FALSE(Rel("gamer:\\x").has_value());
    // a custom song's Latin-1 "é" (0xE9), as UTF-8
    CHECK(Rel("game:\\caf\xE9.dta") == "caf\xC3\xA9.dta");
}

TEST_CASE("game:\\'s files on the host: the writes folder's and the game data's together") {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "band3_overlay_paths_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path writes = root / "writes", data = root / "data";
    fs::create_directories(writes / "themes");
    fs::create_directories(data / "themes");
    fs::create_directories(data / "ui");
    for (const fs::path& file : {writes / "dx_settings.dta", writes / "themes" / "mine.dta",
                                 data / "dx_values.dta", data / "dx_settings.dta",
                                 data / "themes" / "stock.dta"}) {
        std::ofstream(file) << "x";
    }

    CHECK(GameFileExistsIn(writes, data, "dx_settings.dta"));
    CHECK(GameFileExistsIn(writes, data, "dx_values.dta"));
    CHECK(GameFileExistsIn(writes, data, "themes/mine.dta"));
    CHECK(GameFileExistsIn(writes, data, "themes\\stock.dta"));
    CHECK_FALSE(GameFileExistsIn(writes, data, "themes"));
    CHECK_FALSE(GameFileExistsIn(writes, data, "nothing.dta"));

    auto root_files = GameFolderFilesIn(writes, data, "");
    std::sort(root_files.begin(), root_files.end());
    CHECK(root_files == std::vector<std::string>{"dx_settings.dta", "dx_values.dta"});
    auto themes = GameFolderFilesIn(writes, data, "themes");
    std::sort(themes.begin(), themes.end());
    CHECK(themes == std::vector<std::string>{"mine.dta", "stock.dta"});
    CHECK(GameFolderFilesIn(writes, data, "missing").empty());
    fs::remove_all(root, ec);
}

TEST_CASE("game:\\'s folders and a file's bytes on the host, the writes folder's first") {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "band3_overlay_dirs_read_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path writes = root / "writes", data = root / "data";
    fs::create_directories(writes / "Themes");
    fs::create_directories(writes / "mine");
    fs::create_directories(data / "themes");
    fs::create_directories(data / "venues" / "big_club");
    fs::create_directories(writes / "shadowed");
    std::ofstream(data / "shadowed") << "data's file";
    std::ofstream(writes / "dx_settings.dta") << "writes";
    std::ofstream(data / "dx_settings.dta") << "data";
    std::ofstream(data / "venues" / "list.dta") << "venues";

    auto dirs = GameFolderDirsIn(writes, data, "");
    std::sort(dirs.begin(), dirs.end());
    // one "themes", as the writes folder spells it
    CHECK(dirs == std::vector<std::string>{"Themes", "mine", "shadowed", "venues"});
    CHECK(GameFolderDirsIn(writes, data, "venues") == std::vector<std::string>{"big_club"});
    CHECK(GameFolderDirsIn(writes, data, "missing").empty());
    CHECK(GameFolderDirsIn({}, data, "venues") == std::vector<std::string>{"big_club"});

    auto text = [](const std::optional<std::vector<uint8_t>>& bytes) {
        return bytes ? std::optional<std::string>(std::string(bytes->begin(), bytes->end()))
                     : std::nullopt;
    };
    CHECK(text(ReadGameFileIn(writes, data, "dx_settings.dta")) == "writes");
    CHECK(text(ReadGameFileIn(writes, data, "venues/list.dta")) == "venues");
    CHECK(text(ReadGameFileIn({}, data, "dx_settings.dta")) == "data");
    // as GameFileExistsIn: the writes folder's folder hides the game data's file
    CHECK_FALSE(ReadGameFileIn(writes, data, "shadowed").has_value());
    CHECK_FALSE(ReadGameFileIn(writes, data, "venues").has_value());
    CHECK_FALSE(ReadGameFileIn(writes, data, "nothing.dta").has_value());
    fs::remove_all(root, ec);
}

TEST_CASE("an open goes where the file is, or to the writes folder when it changes") {
    const OpenIntent read{false, false, true, false};
    const OpenIntent write_keep{true, false, true, false};
    const OpenIntent overwrite{true, true, false, false};
    const OpenIntent create{true, true, true, false};
    const OpenIntent open_dir{false, false, true, true};
    const OpenIntent create_dir{false, true, true, true};

    // what the writes folder has wins
    CHECK(RouteOpen(read, Presence::kFile, Presence::kFile) == Route::kWrites);
    CHECK(RouteOpen(read, Presence::kFile, Presence::kNone) == Route::kWrites);
    CHECK(RouteOpen(open_dir, Presence::kDirectory, Presence::kNone) == Route::kWrites);
    // a directory both have lists both
    CHECK(RouteOpen(open_dir, Presence::kDirectory, Presence::kDirectory) == Route::kMerged);
    CHECK(RouteOpen(create_dir, Presence::kDirectory, Presence::kDirectory) == Route::kMerged);
    // the game data's, read
    CHECK(RouteOpen(read, Presence::kNone, Presence::kFile) == Route::kData);
    CHECK(RouteOpen(open_dir, Presence::kNone, Presence::kDirectory) == Route::kData);
    CHECK(RouteOpen(create_dir, Presence::kNone, Presence::kDirectory) == Route::kData);
    // the game data's, changed: copied up, or made anew
    CHECK(RouteOpen(write_keep, Presence::kNone, Presence::kFile) == Route::kCopyUpThenWrites);
    CHECK(RouteOpen(create, Presence::kNone, Presence::kFile) == Route::kCopyUpThenWrites);
    CHECK(RouteOpen(overwrite, Presence::kNone, Presence::kFile) == Route::kParentsThenWrites);
    // nowhere yet
    CHECK(RouteOpen(create, Presence::kNone, Presence::kNone) == Route::kParentsThenWrites);
    CHECK(RouteOpen(create_dir, Presence::kNone, Presence::kNone) == Route::kParentsThenWrites);
    CHECK(RouteOpen(read, Presence::kNone, Presence::kNone) == Route::kData);
    CHECK(RouteOpen(write_keep, Presence::kNone, Presence::kNone) == Route::kData);
}
