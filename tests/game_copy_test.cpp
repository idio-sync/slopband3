// Checks what band3 makes of the game_data_root setting's path
// (src/Content/game_copy.h), and that game:\'s host-side reads
// (src/Content/game_overlay_paths.h) see a disc image's files as a folder's.

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "disc_builder.h"
#include "src/Content/game_copy.h"
#include "src/Content/game_overlay_paths.h"

using namespace band3::content;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    explicit TempFolder(const char* name) : path(fs::temp_directory_path() / "band3_game_copy_test" / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

const disc_test::Files kGame = {{"default.xex", "xex"},
                                {"gen/main_xbox.hdr", "disc header"},
                                {"gen/main_xbox_0.ark", "ark"}};

std::string Text(const std::optional<std::vector<uint8_t>>& bytes) {
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string("(none)");
}

std::vector<std::string> Sorted(std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    return names;
}

using Listed = std::vector<std::string>;

}  // namespace

TEST_CASE("game copy: a folder, an .iso and a Games on Demand copy hold the same game") {
    TempFolder folder("kinds");
    for (const auto& [name, data] : kGame) disc_test::WriteFile(folder.path / "extracted" / name, data);
    const std::string volume = disc_test::Volume(kGame).bytes();
    disc_test::WriteFile(folder.path / "Rock Band 3.iso", volume);
    const fs::path package = folder.path / "45410914" / "00007000" / "AABB";
    disc_test::WriteGod(package, kRockBand3Title, volume);

    struct Case {
        fs::path path;
        CopyKind kind;
        fs::path file;
    };
    for (const Case& c : {Case{folder.path / "extracted", CopyKind::kFolder, folder.path / "extracted"},
                          Case{folder.path / "Rock Band 3.iso", CopyKind::kDiscImage, folder.path / "Rock Band 3.iso"},
                          Case{package, CopyKind::kGamesOnDemand, package},
                          Case{folder.path / "45410914", CopyKind::kGamesOnDemand, package}}) {
        CAPTURE(c.path.string());
        const GameCopy copy = OpenGameCopy(c.path);
        CHECK(copy.kind == c.kind);
        CHECK(copy.file == c.file);
        CHECK(copy.error.empty());
        REQUIRE(copy.files);
        CHECK(Text(copy.files->ReadAll("gen/main_xbox.hdr")) == "disc header");
    }
}

TEST_CASE("game copy: an extracted game wins over a Games on Demand copy inside its folder") {
    TempFolder folder("both");
    disc_test::WriteFile(folder.path / "gen" / "main_xbox.hdr", "extracted");
    disc_test::WriteGod(folder.path / "00007000" / "AABB", kRockBand3Title, disc_test::Volume(kGame).bytes());
    const GameCopy copy = OpenGameCopy(folder.path);
    CHECK(copy.kind == CopyKind::kFolder);
    CHECK(Text(copy.files->ReadAll("gen/main_xbox.hdr")) == "extracted");
}

TEST_CASE("game copy: nothing there, and a file that isn't one") {
    TempFolder folder("none");
    CHECK(OpenGameCopy({}).kind == CopyKind::kNone);
    CHECK(OpenGameCopy(folder.path / "missing").kind == CopyKind::kNone);
    REQUIRE(OpenGameCopy(folder.path / "missing").files);
    CHECK_FALSE(OpenGameCopy({}).files->HasFile("default.xex"));
    // a folder without the game is still a folder: the check says what's missing
    CHECK(OpenGameCopy(folder.path).kind == CopyKind::kFolder);
    disc_test::WriteFile(folder.path / "notes.iso", "text");
    const GameCopy copy = OpenGameCopy(folder.path / "notes.iso");
    CHECK(copy.kind == CopyKind::kNone);
    CHECK_FALSE(copy.error.empty());
    REQUIRE(copy.files);
    CHECK_FALSE(copy.files->HasFile("default.xex"));
}

TEST_CASE("game copy: a disc image is read again once it's changed") {
    TempFolder folder("changed");
    const fs::path iso = folder.path / "game.iso";
    disc_test::WriteFile(iso, disc_test::Volume(kGame).bytes());
    const GameCopy first = OpenGameCopy(iso);
    CHECK(OpenGameCopy(iso).files == first.files);
    disc_test::Files other = kGame;
    other["gen/main_xbox.hdr"] = "another copy's header";
    disc_test::WriteFile(iso, disc_test::Volume(other).bytes());
    fs::last_write_time(iso, fs::last_write_time(iso) + std::chrono::seconds(5));
    CHECK(Text(OpenGameCopy(iso).files->ReadAll("gen/main_xbox.hdr")) == "another copy's header");
}

TEST_CASE("game copy: game:\\ over a disc image, with the writes folder and an import") {
    TempFolder folder("overlay");
    const fs::path iso = folder.path / "game.iso";
    disc_test::WriteFile(iso, disc_test::Volume(kGame).bytes());
    disc_test::WriteFile(folder.path / "import" / "gen" / "extra.milo", "import");
    disc_test::WriteFile(folder.path / "writes" / "gen" / "main_xbox_0.ark", "written");
    GameLayers layers;
    layers.writes = folder.path / "writes";
    layers.read_only = {folder.path / "import", iso};
    layers.data = OpenGameCopy(iso).files;

    CHECK(PresenceInLayer(layers, 1, "GEN\\main_xbox.hdr") == Presence::kFile);
    CHECK(PresenceInLayer(layers, 1, "gen") == Presence::kDirectory);
    CHECK(PresenceInLayer(layers, 1, "") == Presence::kDirectory);
    CHECK(PresenceInLayer(layers, 1, "gen/none") == Presence::kNone);
    const ReadOnlyFind gen = FindReadOnly(layers, "gen");
    CHECK(gen.presence == Presence::kDirectory);
    CHECK(gen.directories == 2);
    CHECK(GameFileExistsIn(layers, "default.xex"));
    CHECK(Text(ReadGameFileIn(layers, "gen\\main_xbox.hdr")) == "disc header");
    CHECK(Text(ReadGameFileIn(layers, "gen\\main_xbox_0.ark")) == "written");
    CHECK(Text(ReadGameFileIn(layers, "gen\\extra.milo")) == "import");
    CHECK(Sorted(GameFolderFilesIn(layers, "gen")) == Listed{"extra.milo", "main_xbox.hdr", "main_xbox_0.ark"});
    CHECK(GameFolderDirsIn(layers, "") == Listed{"gen"});

    // a file the game changes, copied out of the image and out of an import
    std::string error;
    const fs::path to = folder.path / "writes" / "copied.hdr";
    REQUIRE_MESSAGE(CopyLayerFile(layers, 1, "GEN/main_xbox.hdr", to, error), error);
    CHECK(Text(FolderSource(folder.path / "writes")->ReadAll("copied.hdr")) == "disc header");
    REQUIRE_MESSAGE(CopyLayerFile(layers, 0, "gen\\extra.milo", to, error), error);
    CHECK(Text(FolderSource(folder.path / "writes")->ReadAll("copied.hdr")) == "import");
    const fs::path none = folder.path / "writes" / "none.hdr";
    CHECK_FALSE(CopyLayerFile(layers, 1, "gen/none.hdr", none, error));
    CHECK_FALSE(error.empty());
    CHECK(FolderSource(folder.path / "writes")->List("").size() == 2);
}
