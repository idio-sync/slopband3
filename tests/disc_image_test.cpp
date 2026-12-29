// Checks opening an .iso and a Games on Demand copy (src/Content/disc_image.h),
// over small images disc_builder.h makes.

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "disc_builder.h"
#include "src/Content/disc_image.h"

using namespace band3::content;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kRockBand3 = 0x45410914;

struct TempFolder {
    fs::path path;
    explicit TempFolder(const char* name) : path(fs::temp_directory_path() / "band3_disc_image_test" / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// bytes that differ from block to block, so a block read from the wrong place shows
std::string Pattern(size_t size) {
    std::string out(size, '\0');
    uint32_t v = 0x12345678;
    for (char& c : out) {
        v = v * 1664525 + 1013904223;
        c = char(v >> 24);
    }
    return out;
}

disc_test::Files Game() {
    return {{"default.xex", "the xex"},
            {"gen/main_xbox.hdr", "the header"},
            // past a Games on Demand copy's first table of hashes (0xCC blocks)
            {"gen/main_xbox_0.ark", Pattern(0xCC * 0x1000 * 2 + 777)},
            {"gen/main_xbox_1.ark", Pattern(5000)},
            {"gen/empty.ark", ""},
            {"AvatarAwards", "awards"},
            {"nxeart", "art"}};
}

void CheckHolds(const GameSource& source, const disc_test::Files& files) {
    for (const auto& [path, data] : files) {
        CAPTURE(path);
        const auto entry = source.Stat(path);
        REQUIRE(entry);
        CHECK(entry->size == data.size());
        CHECK(entry->complete);
        const auto read = source.ReadAll(path);
        REQUIRE(read);
        CHECK(std::string(read->begin(), read->end()) == data);
    }
}

}  // namespace

TEST_CASE("disc image: every file of an .iso") {
    TempFolder folder("iso");
    const fs::path iso = folder.path / "Rock Band 3.iso";
    disc_test::WriteFile(iso, disc_test::Volume(Game()).bytes());
    std::string error;
    const auto source = OpenDiscImage(iso, &error);
    REQUIRE_MESSAGE(source, error);
    CheckHolds(*source, Game());
    CHECK(source->List("").size() == 4);
    CHECK(source->List("gen").size() == 4);
    CHECK(source->HasFile("GEN\\MAIN_XBOX.HDR"));
}

TEST_CASE("disc image: an .iso whose game partition isn't at its start") {
    TempFolder folder("partition");
    const fs::path iso = folder.path / "game.iso";
    // XGD3's place, the nearest a real disc has it
    disc_test::WriteFile(iso, std::string(0x2080000, '\0') + disc_test::Volume(Game()).bytes());
    std::string error;
    const auto source = OpenDiscImage(iso, &error);
    REQUIRE_MESSAGE(source, error);
    CheckHolds(*source, Game());
}

TEST_CASE("disc image: every file of a Games on Demand copy") {
    TempFolder folder("god");
    const fs::path package = folder.path / "00007000" / "AABBCCDD";
    disc_test::WriteGod(package, kRockBand3, disc_test::Volume(Game()).bytes());
    std::string error;
    const auto source = OpenDiscImage(package, &error);
    REQUIRE_MESSAGE(source, error);
    CheckHolds(*source, Game());
}

TEST_CASE("disc image: every file of a Games on Demand copy iso2god made") {
    TempFolder folder("iso2god");
    const fs::path package = folder.path / "00007000" / "AABBCCDD";
    disc_test::WriteGod(package, kRockBand3, disc_test::Volume(Game()).bytes(), false);
    std::string error;
    const auto source = OpenDiscImage(package, &error);
    REQUIRE_MESSAGE(source, error);
    CheckHolds(*source, Game());
}

TEST_CASE("disc image: an .iso cut short says which files aren't whole") {
    TempFolder folder("cut");
    const fs::path iso = folder.path / "game.iso";
    std::string bytes = disc_test::Volume({{"a", Pattern(3000)}, {"b", Pattern(9000)}}).bytes();
    disc_test::WriteFile(iso, bytes);
    std::string error;
    auto source = OpenDiscImage(iso, &error);
    REQUIRE_MESSAGE(source, error);
    CHECK(source->Stat("b")->complete);
    source.reset();
    // point b past the image's end, as a real disc's files after a cut are
    const size_t root = size_t(uint8_t(bytes[32 * 0x800 + 20])) * 0x800;
    const size_t record = bytes.compare(root + 14, 1, "b") == 0 ? root : root + 16;
    REQUIRE(bytes[record + 14] == 'b');
    disc_test::PutLe32(bytes, record + 4, uint32_t(bytes.size() / 0x800) - 1);
    disc_test::WriteFile(iso, bytes);
    source = OpenDiscImage(iso, &error);
    REQUIRE_MESSAGE(source, error);
    CHECK(source->Stat("a")->complete);
    CHECK_FALSE(source->Stat("b")->complete);
}

TEST_CASE("disc image: a Games on Demand copy missing a data file says so") {
    TempFolder folder("missing_data");
    const fs::path package = folder.path / "AABBCCDD";
    disc_test::WriteGod(package, kRockBand3, disc_test::Volume(Game()).bytes());
    std::string header = disc_test::PackageHeader(0x7000, kRockBand3, 3, 1);
    header[0x391] = 0x40;
    header[0x395] = 0x11;
    disc_test::WriteFile(package, header);
    std::string error;
    CHECK(OpenDiscImage(package, &error) == nullptr);
    CHECK(error.find("3 data files") != std::string::npos);
    CHECK(error.find("1") != std::string::npos);
}

TEST_CASE("disc image: other files aren't one") {
    TempFolder folder("other");
    std::string error;
    disc_test::WriteFile(folder.path / "notes.iso", "just some text");
    CHECK(OpenDiscImage(folder.path / "notes.iso", &error) == nullptr);
    CHECK_FALSE(error.empty());
    disc_test::WriteFile(folder.path / "empty.iso", "");
    CHECK(OpenDiscImage(folder.path / "empty.iso", &error) == nullptr);
    CHECK(OpenDiscImage(folder.path / "missing.iso", &error) == nullptr);
    CHECK(OpenDiscImage(folder.path, &error) == nullptr);
    // DLC is a package, and not a game
    disc_test::WriteFile(folder.path / "dlc", disc_test::PackageHeader(2, kRockBand3));
    CHECK(OpenDiscImage(folder.path / "dlc", &error) == nullptr);
}

TEST_CASE("disc image: a damaged file table is an error, not a hang") {
    TempFolder folder("damaged");
    std::string bytes = disc_test::Volume({{"a", "1"}, {"b", "2"}, {"c", "3"}}).bytes();
    const size_t root = size_t(uint8_t(bytes[32 * 0x800 + 20])) * 0x800;
    // the second record's left is itself
    const size_t second = root + 16;
    bytes[second] = 4;
    disc_test::WriteFile(folder.path / "loop.iso", bytes);
    std::string error;
    CHECK(OpenDiscImage(folder.path / "loop.iso", &error) == nullptr);
    CHECK_FALSE(error.empty());
    // the root folder past the image's end
    disc_test::PutLe32(bytes, 32 * 0x800 + 20, 0x00FFFFFF);
    disc_test::WriteFile(folder.path / "root.iso", bytes);
    CHECK(OpenDiscImage(folder.path / "root.iso", &error) == nullptr);
}

TEST_CASE("disc image: the game's package found beside its DLC") {
    TempFolder folder("find");
    const fs::path title = folder.path / "Content" / "0000000000000000" / "45410914";
    disc_test::WriteFile(title / "00000002" / "AAAA_DLC", disc_test::PackageHeader(2, kRockBand3));
    disc_test::WriteFile(title / "000B0000" / "tu", disc_test::PackageHeader(0xB0000, kRockBand3));
    CHECK(FindGodPackage(title, kRockBand3).empty());
    // another game's
    disc_test::WriteGod(folder.path / "Content" / "0000000000000000" / "45410869" / "00007000" / "RB2",
                        0x45410869, disc_test::Volume(Game()).bytes());
    CHECK(FindGodPackage(folder.path / "Content", kRockBand3).empty());
    const fs::path package = title / "00007000" / "BBBB";
    disc_test::WriteGod(package, kRockBand3, disc_test::Volume(Game()).bytes());
    CHECK(FindGodPackage(title / "00007000", kRockBand3) == package);
    CHECK(FindGodPackage(title, kRockBand3) == package);
    CHECK(FindGodPackage(folder.path / "Content", kRockBand3) == package);
    CHECK(FindGodPackage(folder.path / "missing", kRockBand3).empty());
    const auto header = ReadGodHeader(package);
    REQUIRE(header);
    CHECK(header->title_id == kRockBand3);
    CHECK(header->data_files == 1);
    CHECK_FALSE(ReadGodHeader(title / "00000002" / "AAAA_DLC"));
}
