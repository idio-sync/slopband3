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

namespace {

// game:\ as main's content imports lay it out: writes, then two import layers
// (rb2 before rb1), then the game data, which keeps a legacy imports folder
// of its own (assets\imports) that game:\ doesn't show
struct ImportLayersFixture {
    std::filesystem::path root, writes, rb2, rb1, data;
    GameLayers layers;

    ImportLayersFixture() {
        namespace fs = std::filesystem;
        root = fs::temp_directory_path() / "band3_overlay_import_layers_test";
        std::error_code ec;
        fs::remove_all(root, ec);
        writes = root / "writes";
        rb2 = root / "user" / "imports" / "rb2" / "game";
        rb1 = root / "user" / "imports" / "rb1" / "game";
        data = root / "data";
        const fs::path legacy = data / "imports";
        for (const fs::path& dir : {writes / "world" / "venue", rb2 / "world" / "venue" / "arena" / "rb2_a",
                                    rb1 / "world" / "venue" / "arena" / "rb1_a", rb1 / "videos",
                                    data / "world" / "venue" / "arena" / "rb3_a", legacy / "char"}) {
            fs::create_directories(dir);
        }
        auto put = [](const fs::path& file, const char* text) { std::ofstream(file) << text; };
        put(rb2 / "videos.dta", "rb2");
        put(rb1 / "videos.dta", "rb1");
        put(rb1 / "videos" / "rb1_intro.bik", "intro");
        put(data / "videos.dta", "data");
        put(data / "ui.dta", "ui");
        put(legacy / "char" / "x.milo", "legacy");
        put(writes / "ui.dta", "written");
        layers = GameLayers{writes, {rb2, rb1, legacy, data}, HiddenIn(data, {rb2, rb1, legacy})};
    }
    ~ImportLayersFixture() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

std::string Text(const std::optional<std::vector<uint8_t>>& bytes) {
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string("(none)");
}

std::vector<std::string> Sorted(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

TEST_CASE("an imports layer kept inside the game data is hidden there") {
    namespace fs = std::filesystem;
    const fs::path data = fs::path("C:/game");
    CHECK(HiddenIn(data, {data / "imports", fs::path("C:/user/imports/rb1/game")}) ==
          std::vector<std::string>{"imports"});
    CHECK(HiddenIn(data, {data / "assets" / "imports"}) == std::vector<std::string>{"assets\\imports"});
    CHECK(HiddenIn(data, {}).empty());
    CHECK(HiddenIn(data, {data}).empty());
}

TEST_CASE("game:\\ with content imports: the first layer that has a file wins") {
    ImportLayersFixture f;
    const GameLayers& layers = f.layers;
    // the writes folder over everything, then rb2, rb1, the legacy folder, the game data
    CHECK(Text(ReadGameFileIn(layers, "ui.dta")) == "written");
    CHECK(Text(ReadGameFileIn(layers, "videos.dta")) == "rb2");
    CHECK(Text(ReadGameFileIn(layers, "videos/rb1_intro.bik")) == "intro");
    CHECK(Text(ReadGameFileIn(layers, "char/x.milo")) == "legacy");
    CHECK(GameFileExistsIn(layers, "videos\\rb1_intro.bik"));
    // the legacy folder isn't game:\imports
    CHECK_FALSE(GameFileExistsIn(layers, "imports/char/x.milo"));
    CHECK(Text(ReadGameFileIn(layers, "imports/char/x.milo")) == "(none)");

    const ReadOnlyFind videos = FindReadOnly(layers, "videos.dta");
    CHECK(videos.presence == Presence::kFile);
    CHECK(videos.layer == 0);
    const ReadOnlyFind intro = FindReadOnly(layers, "videos\\rb1_intro.bik");
    CHECK(intro.layer == 1);
    const ReadOnlyFind arena = FindReadOnly(layers, "world\\venue\\arena");
    CHECK(arena.presence == Presence::kDirectory);
    CHECK(arena.layer == 0);
    CHECK(arena.directories == 3);
    CHECK(FindReadOnly(layers, "imports").presence == Presence::kNone);
    CHECK(FindReadOnly(layers, "imports\\char").presence == Presence::kNone);
    CHECK(FindReadOnly(layers, "nothing").presence == Presence::kNone);
}

TEST_CASE("game:\\ with content imports lists every layer's folder, each name once") {
    ImportLayersFixture f;
    const GameLayers& layers = f.layers;
    CHECK(Sorted(GameFolderDirsIn(layers, "world/venue/arena")) ==
          std::vector<std::string>{"rb1_a", "rb2_a", "rb3_a"});
    CHECK(Sorted(GameFolderFilesIn(layers, "")) == std::vector<std::string>{"ui.dta", "videos.dta"});
    // the game data's imports folder is left out of its listing; the legacy
    // layer's own folders are listed
    CHECK(Sorted(GameFolderDirsIn(layers, "")) == std::vector<std::string>{"char", "videos", "world"});
    CHECK(HiddenChildren(layers, "") == std::vector<std::string>{"imports"});
    CHECK(HiddenChildren(layers, "world").empty());
}
