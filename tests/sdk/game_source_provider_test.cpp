// Checks a disc image served to the SDK as the game's file tree
// (src/Content/game_source_provider.h).

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include <rex/filesystem/file_system_error.h>

#include "src/Content/disc_image.h"
#include "src/Content/game_source_provider.h"
#include "tests/disc_builder.h"

namespace rfs = rex::filesystem;
using namespace band3::content;

namespace {

struct Image {
    std::filesystem::path path = std::filesystem::temp_directory_path() / "band3_game_source_provider_test.iso";
    std::shared_ptr<rfs::IFileSystemProvider> tree;

    Image() {
        disc_test::WriteFile(path, disc_test::Volume({{"default.xex", "0123456789"},
                                                      {"gen/main_xbox.hdr", "header"},
                                                      {"gen/empty.ark", ""}})
                                       .bytes());
        std::string error;
        const auto source = OpenDiscImage(path, &error);
        REQUIRE_MESSAGE(source, error);
        tree = GameSourceProvider(source);
        REQUIRE(tree);
    }
    ~Image() {
        tree.reset();
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

}  // namespace

TEST_CASE("game source provider: the tree lists as the image has it") {
    Image image;
    const auto root = image.tree->Stat("");
    REQUIRE(root);
    CHECK(rex::HasFlags(root->attributes, rfs::FileAttributes::kDirectory));
    const auto top = image.tree->List("");
    REQUIRE(top);
    std::vector<std::string> names;
    for (const auto& stat : *top) names.push_back(stat.name);
    std::sort(names.begin(), names.end());
    CHECK(names == std::vector<std::string>{"default.xex", "gen"});
    const auto xex = image.tree->Stat("DEFAULT.XEX");
    REQUIRE(xex);
    CHECK(xex->name == "default.xex");
    CHECK(xex->size == 10);
    CHECK_FALSE(rex::HasFlags(xex->attributes, rfs::FileAttributes::kDirectory));
    const auto gen = image.tree->List("gen");
    REQUIRE(gen);
    CHECK(gen->size() == 2);
    CHECK_FALSE(image.tree->Stat("gen\\none"));
    CHECK_FALSE(image.tree->List("none"));
}

TEST_CASE("game source provider: files read at offsets, and past their end") {
    Image image;
    const auto file = image.tree->Open("default.xex");
    REQUIRE(file);
    CHECK((*file)->GetSize() == 10);
    std::vector<rex::u8> out(4);
    const auto middle = (*file)->Read(out, 3);
    REQUIRE(middle);
    CHECK(*middle == 4);
    CHECK(std::string(out.begin(), out.end()) == "3456");
    const auto last = (*file)->Read(out, 8);
    REQUIRE(last);
    CHECK(*last == 2);
    CHECK_FALSE(image.tree->Open("gen"));
    CHECK_FALSE(image.tree->Open("none"));
}

TEST_CASE("game source provider: a read that fails is an error, not a crash") {
    const auto source = ExtentSource({std::filesystem::temp_directory_path() / "band3_no_such_image.iso"},
                                     {{"a", false, 4, {{0, 0, 4}}}});
    const auto tree = GameSourceProvider(source);
    REQUIRE(tree);
    const auto file = tree->Open("a");
    REQUIRE(file);
    std::vector<rex::u8> out(4);
    CHECK_FALSE((*file)->Read(out, 0));
}
