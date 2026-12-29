#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "src/Content/game_source.h"

using namespace band3::content;
namespace fs = std::filesystem;

namespace {

// a folder of its own for each test, gone after it
struct TempFolder {
    fs::path path;
    explicit TempFolder(const char* name) : path(fs::temp_directory_path() / "band3_game_source_test" / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void Write(const char* relative, const std::string& text) const {
        const fs::path file = path / fs::path(relative);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }
};

std::string Text(const std::optional<std::vector<uint8_t>>& bytes) {
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string("(none)");
}

std::vector<std::string> Names(const std::vector<GameSource::Entry>& entries) {
    std::vector<std::string> names;
    for (const auto& e : entries) names.push_back(e.name + (e.directory ? "\\" : ""));
    std::sort(names.begin(), names.end());
    return names;
}

using Listed = std::vector<std::string>;

}  // namespace

TEST_CASE("game source: a folder's files, in any case and with either separator") {
    TempFolder folder("folder");
    folder.Write("default.xex", "xex");
    folder.Write("gen/main_xbox.hdr", "header");
    const auto source = FolderSource(folder.path);
    CHECK(Text(source->ReadAll("default.xex")) == "xex");
    CHECK(Text(source->ReadAll("gen/main_xbox.hdr")) == "header");
    CHECK(Text(source->ReadAll("GEN\\Main_Xbox.HDR")) == "header");
    CHECK(source->HasFile(".\\gen\\main_xbox.hdr"));
    CHECK_FALSE(source->HasFile("gen"));
    CHECK_FALSE(source->HasFile("gen/patch_xbox.hdr"));
    CHECK(Names(source->List("")) == Listed{"default.xex", "gen\\"});
    CHECK(Names(source->List("gen")) == Listed{"main_xbox.hdr"});
    CHECK(source->List("default.xex").empty());
    const auto root = source->Stat("");
    REQUIRE(root);
    CHECK(root->directory);
    const auto header = source->Stat("gen/main_xbox.hdr");
    REQUIRE(header);
    CHECK(header->size == 6);
    CHECK(header->complete);
}

TEST_CASE("game source: a path can't leave its folder") {
    TempFolder folder("escape");
    folder.Write("inside/a.txt", "a");
    folder.Write("secret.txt", "secret");
    const auto source = FolderSource(folder.path / "inside");
    CHECK(source->HasFile("a.txt"));
    CHECK_FALSE(source->HasFile("../secret.txt"));
    CHECK_FALSE(source->HasFile("x\\..\\..\\secret.txt"));
}

TEST_CASE("game source: a folder that isn't there has nothing") {
    const auto source = FolderSource(fs::temp_directory_path() / "band3_game_source_test" / "missing");
    CHECK_FALSE(source->Stat(""));
    CHECK(source->List("").empty());
    CHECK(source->Open("default.xex") == nullptr);
    // no folder chosen isn't the folder band3 runs in
    CHECK_FALSE(FolderSource({})->Stat(""));
}

TEST_CASE("game source: a file read in pieces, and whole up to a size") {
    TempFolder folder("pieces");
    folder.Write("a.bin", "0123456789");
    const auto source = FolderSource(folder.path);
    const auto file = source->Open("a.bin");
    REQUIRE(file);
    CHECK(file->Size() == 10);
    std::vector<uint8_t> out(4);
    CHECK(file->Read(3, out) == 4);
    CHECK(std::string(out.begin(), out.end()) == "3456");
    CHECK(file->Read(8, out) == 2);
    CHECK(file->Read(10, out) == 0);
    CHECK(Text(source->ReadAll("a.bin", 10)) == "0123456789");
    CHECK_FALSE(source->ReadAll("a.bin", 9));
}

TEST_CASE("game source: a version's files over the copy's") {
    TempFolder copy("copy"), version("version");
    copy.Write("default.xex", "disc xex");
    copy.Write("gen/main_xbox.hdr", "main");
    version.Write("default.xex", "tu5 xex");
    version.Write("gen/patch_xbox.hdr", "patch");
    const auto source = LayeredSource(FolderSource(version.path), FolderSource(copy.path));
    CHECK(Text(source->ReadAll("DEFAULT.xex")) == "tu5 xex");
    CHECK(Text(source->ReadAll("gen/main_xbox.hdr")) == "main");
    CHECK(Text(source->ReadAll("gen/patch_xbox.hdr")) == "patch");
    CHECK(Names(source->List("")) == Listed{"default.xex", "gen\\"});
    CHECK(Names(source->List("gen")) == Listed{"main_xbox.hdr", "patch_xbox.hdr"});
}

TEST_CASE("game source: a disc image's files, put together from its extents") {
    TempFolder folder("image");
    folder.Write("Data0000", "xxHEADxxxxMAIN1");
    folder.Write("Data0001", "MAIN2xxx");
    const auto source = ExtentSource(
        {folder.path / "Data0000", folder.path / "Data0001"},
        {{"default.xex", false, 4, {{0, 2, 4}}},
         {"gen", true, 0, {}},
         {"gen\\main_xbox_0.ark", false, 10, {{0, 10, 5}, {1, 0, 5}}},
         {"gen\\empty", false, 0, {}}});
    CHECK(Text(source->ReadAll("default.xex")) == "HEAD");
    CHECK(Text(source->ReadAll("Gen/Main_Xbox_0.ark")) == "MAIN1MAIN2");
    CHECK(Text(source->ReadAll("gen/empty")) == "");
    CHECK(Names(source->List("")) == Listed{"default.xex", "gen\\"});
    CHECK(Names(source->List("GEN")) == Listed{"empty", "main_xbox_0.ark"});
    const auto file = source->Open("gen/main_xbox_0.ark");
    REQUIRE(file);
    std::vector<uint8_t> out(4);
    CHECK(file->Read(3, out) == 4);
    CHECK(std::string(out.begin(), out.end()) == "N1MA");
    CHECK(file->Read(8, out) == 2);
    CHECK(file->Read(10, out) == 0);
}

TEST_CASE("game source: a disc image cut short says which files aren't all there") {
    TempFolder folder("cut");
    folder.Write("game.iso", "AAAABB");
    const auto source = ExtentSource({folder.path / "game.iso"},
                                     {{"a", false, 4, {{0, 0, 4}}}, {"b", false, 4, {{0, 4, 4}}}});
    REQUIRE(source->Stat("a"));
    REQUIRE(source->Stat("b"));
    CHECK(source->Stat("a")->complete);
    CHECK_FALSE(source->Stat("b")->complete);
    CHECK(Text(source->ReadAll("a")) == "AAAA");
    CHECK_FALSE(source->ReadAll("b"));
}

TEST_CASE("game source: a disc image's file whose extents don't cover it isn't complete") {
    TempFolder folder("short_extents");
    folder.Write("game.iso", "AAAABBBB");
    const auto source = ExtentSource({folder.path / "game.iso"},
                                     {{"a", false, 8, {{0, 0, 4}}}, {"b", false, 4, {{7, 0, 4}}}});
    REQUIRE(source->Stat("a"));
    CHECK_FALSE(source->Stat("a")->complete);
    CHECK_FALSE(source->ReadAll("a"));
    // a data file the image doesn't have
    REQUIRE(source->Stat("b"));
    CHECK_FALSE(source->Stat("b")->complete);
    CHECK_FALSE(source->ReadAll("b"));
}

TEST_CASE("game source: an open file outlives its source") {
    TempFolder folder("outlive");
    folder.Write("game.iso", "AAAABBBB");
    auto source = ExtentSource({folder.path / "game.iso"}, {{"b", false, 4, {{0, 4, 4}}}});
    auto file = source->Open("b");
    source.reset();
    REQUIRE(file);
    std::vector<uint8_t> out(4);
    CHECK(file->Read(0, out) == 4);
    CHECK(std::string(out.begin(), out.end()) == "BBBB");
}
