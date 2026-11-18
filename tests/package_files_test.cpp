// Checks reading files out of a package by their paths (src/Content/package_files.cpp),
// which the launcher's song list and the song audio reader use; packages built
// by stfs_builder.h.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "src/Content/package_files.h"
#include "stfs_builder.h"

namespace fs = std::filesystem;
using band3::content::PackageFiles;

namespace {

using namespace stfs_test;

fs::path WriteTemp(const std::string& name, const std::vector<uint8_t>& bytes) {
    const fs::path path = fs::temp_directory_path() / ("band3_package_files_test_" + name);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                std::streamsize(bytes.size()));
    return path;
}

struct Package {
    Built built;
    fs::path path;
    Package() {
        built = Build(1, 40,
                      {
                          {"songs", 0xFFFF, true, false, {}, 0},
                          {"songs.dta", 0, false, false, {2}, 1234},
                          {"gen", 0, true, false, {}, 0},
                          {"song.mogg", 2, false, true, {3, 4, 5}, 3 * 0x1000 - 9},
                      });
        path = WriteTemp("pkg", built.bytes);
    }
    ~Package() { fs::remove(path); }
};

}  // namespace

TEST_CASE("PackageFiles sizes a file by its path, whatever its case and slashes") {
    Package p;
    auto files = PackageFiles::Open(p.path);
    REQUIRE(files);
    CHECK(files->Size("songs\\songs.dta") == 1234u);
    CHECK(files->Size("SONGS\\Songs.DTA") == 1234u);
    CHECK(files->Size("songs/gen/song.mogg") == uint64_t(3 * 0x1000 - 9));
    CHECK_FALSE(files->Size("songs\\missing.dta").has_value());
    CHECK_FALSE(files->Size("songs").has_value());  // a folder isn't a file
}

TEST_CASE("PackageFiles reads a whole file and a piece of one") {
    Package p;
    auto files = PackageFiles::Open(p.path);
    REQUIRE(files);
    const auto& mogg = p.built.contents.at("song.mogg");
    std::vector<uint8_t> whole(mogg.size());
    CHECK(files->Read("songs\\gen\\song.mogg", 0, whole));
    CHECK(whole == mogg);
    std::vector<uint8_t> piece(0x1800);
    CHECK(files->Read("songs\\gen\\song.mogg", 0x800, piece));
    CHECK(piece == std::vector<uint8_t>(mogg.begin() + 0x800, mogg.begin() + 0x2000));
}

TEST_CASE("PackageFiles refuses a read past a file's end or of a missing file") {
    Package p;
    auto files = PackageFiles::Open(p.path);
    REQUIRE(files);
    std::vector<uint8_t> past(16);
    CHECK_FALSE(files->Read("songs\\songs.dta", 1230, past));
    CHECK_FALSE(files->Read("songs\\none.dta", 0, past));
}

TEST_CASE("PackageFiles opens nothing that isn't an STFS package") {
    const fs::path path = WriteTemp("junk", std::vector<uint8_t>(0x10000, 0x5A));
    CHECK_FALSE(PackageFiles::Open(path));
    fs::remove(path);
}
