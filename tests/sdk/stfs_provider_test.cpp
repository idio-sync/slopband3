// Checks an STFS package served to the SDK as a file tree
// (src/Content/stfs_provider.h), over packages built by stfs_builder.h.

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <rex/filesystem/file_system_error.h>

#include "src/Content/stfs_provider.h"
#include "tests/stfs_builder.h"

namespace fs = rex::filesystem;
using band3::content::OpenStfsProvider;

namespace {

std::filesystem::path WriteTemp(const std::string& name, const std::vector<uint8_t>& bytes) {
    const auto path = std::filesystem::temp_directory_path() / ("band3_stfs_provider_test_" + name);
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return path;
}

// where the builder puts a file table entry
uint64_t TableEntry(uint32_t index) {
    return stfs_test::kDataStart + uint64_t(stfs_test::DataBlock(0, 1)) * 0x1000 + index * 0x40;
}

struct Package {
    stfs_test::Built built;
    std::filesystem::path path;
    std::shared_ptr<fs::IFileSystemProvider> tree;

    Package() {
        built = stfs_test::Build(1, 40,
                                 {
                                     {"songs", 0xFFFF, true, false, {}, 0},
                                     {"songs.dta", 0, false, false, {2}, 1234},
                                     {"Gen", 0, true, false, {}, 0},
                                     {"song.mogg", 2, false, false, {3, 9, 5}, 3 * 0x1000 - 9},
                                     // its second block is outside the package
                                     {"broken.bin", 0, false, false, {6, 99}, 0x1800},
                                 });
        // songs.dta: made 2010-10-26 12:34:56, changed a day later
        stfs_test::PutBe16(built.bytes, TableEntry(1) + 0x38, (30 << 9) | (10 << 5) | 26);
        stfs_test::PutBe16(built.bytes, TableEntry(1) + 0x3A, (12 << 11) | (34 << 5) | 28);
        stfs_test::PutBe16(built.bytes, TableEntry(1) + 0x3C, (30 << 9) | (10 << 5) | 27);
        stfs_test::PutBe16(built.bytes, TableEntry(1) + 0x3E, (12 << 11) | (34 << 5) | 28);
        path = WriteTemp("pkg", built.bytes);
        std::string why;
        tree = OpenStfsProvider(path, &why);
        REQUIRE_MESSAGE(tree, why);
    }
    ~Package() {
        tree.reset();
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

std::vector<std::string> Names(const std::vector<fs::FileStat>& stats) {
    std::vector<std::string> names;
    for (const auto& stat : stats) names.push_back(stat.name);
    std::ranges::sort(names);
    return names;
}

}  // namespace

TEST_CASE("OpenStfsProvider lists each folder's own files and folders") {
    Package p;
    auto root = p.tree->List("");
    REQUIRE(root);
    CHECK(Names(*root) == std::vector<std::string>{"songs"});
    CHECK(fs::HasFlags(root->front().attributes, fs::FileAttributes::kDirectory));
    auto songs = p.tree->List("songs");
    REQUIRE(songs);
    CHECK(Names(*songs) == std::vector<std::string>{"Gen", "broken.bin", "songs.dta"});
    auto gen = p.tree->List("songs\\Gen");
    REQUIRE(gen);
    CHECK(Names(*gen) == std::vector<std::string>{"song.mogg"});
}

TEST_CASE("OpenStfsProvider lists no folder that isn't there") {
    Package p;
    auto missing = p.tree->List("songs\\none");
    REQUIRE_FALSE(missing);
    CHECK(fs::CodeOf(missing.error()) == fs::FileSystemError::kNotFound);
}

TEST_CASE("OpenStfsProvider finds a file by its path in any case, named as the package has it") {
    Package p;
    auto stat = p.tree->Stat("SONGS\\gen\\Song.MOGG");
    REQUIRE(stat);
    CHECK(stat->name == "song.mogg");
    CHECK(stat->size == 3 * 0x1000 - 9);
    CHECK_FALSE(fs::HasFlags(stat->attributes, fs::FileAttributes::kDirectory));
    auto missing = p.tree->Stat("songs\\none.dta");
    REQUIRE_FALSE(missing);
    CHECK(fs::CodeOf(missing.error()) == fs::FileSystemError::kNotFound);
}

TEST_CASE("OpenStfsProvider has the root folder at the empty path") {
    Package p;
    auto stat = p.tree->Stat("");
    REQUIRE(stat);
    CHECK(fs::HasFlags(stat->attributes, fs::FileAttributes::kDirectory));
}

TEST_CASE("OpenStfsProvider gives a file the package's times") {
    Package p;
    auto stat = p.tree->Stat("songs\\songs.dta");
    REQUIRE(stat);
    constexpr uint64_t kMade = 129325700960000000ULL;
    constexpr uint64_t kDay = 24ULL * 60 * 60 * 10'000'000;
    CHECK(stat->create_time == kMade);
    CHECK(stat->write_time == kMade + kDay);
    CHECK(stat->access_time == kMade + kDay);
}

TEST_CASE("OpenStfsProvider reads a file at any offset, short only at its end") {
    Package p;
    const auto& mogg = p.built.contents.at("song.mogg");
    auto reader = p.tree->Open("songs\\Gen\\song.mogg");
    REQUIRE(reader);
    CHECK((*reader)->GetSize() == mogg.size());
    std::vector<uint8_t> piece(0x1800);
    auto got = (*reader)->Read(piece, 0x800);
    REQUIRE(got);
    CHECK(*got == piece.size());
    CHECK(piece == std::vector<uint8_t>(mogg.begin() + 0x800, mogg.begin() + 0x2000));
    got = (*reader)->Read(piece, mogg.size() - 100);
    REQUIRE(got);
    CHECK(*got == 100);
    CHECK(std::equal(mogg.end() - 100, mogg.end(), piece.begin()));
    got = (*reader)->Read(piece, mogg.size());
    REQUIRE(got);
    CHECK(*got == 0);
}

TEST_CASE("OpenStfsProvider's open file reads on after the package is let go") {
    Package p;
    auto reader = p.tree->Open("songs\\songs.dta");
    REQUIRE(reader);
    p.tree.reset();
    std::vector<uint8_t> all(1234);
    auto got = (*reader)->Read(all, 0);
    REQUIRE(got);
    CHECK(*got == all.size());
    CHECK(all == p.built.contents.at("songs.dta"));
}

TEST_CASE("OpenStfsProvider fails a damaged file's reads, and only those") {
    Package p;
    auto broken = p.tree->Open("songs\\broken.bin");
    REQUIRE(broken);
    std::vector<uint8_t> buffer(16);
    for (int i = 0; i < 2; i++) {
        auto got = (*broken)->Read(buffer, 0);
        REQUIRE_FALSE(got);
        CHECK(fs::CodeOf(got.error()) == fs::FileSystemError::kCorrupt);
    }
    auto good = p.tree->Open("songs\\songs.dta");
    REQUIRE(good);
    CHECK((*good)->Read(buffer, 0));
}

TEST_CASE("OpenStfsProvider opens no folder and no missing file") {
    Package p;
    auto folder = p.tree->Open("songs");
    REQUIRE_FALSE(folder);
    CHECK(fs::CodeOf(folder.error()) == fs::FileSystemError::kIsDirectory);
    auto missing = p.tree->Open("songs\\none.dta");
    REQUIRE_FALSE(missing);
    CHECK(fs::CodeOf(missing.error()) == fs::FileSystemError::kNotFound);
}

TEST_CASE("OpenStfsProvider says why a file isn't an STFS package") {
    const auto path = WriteTemp("junk", std::vector<uint8_t>(0x10000, 0x5A));
    std::string why;
    CHECK_FALSE(OpenStfsProvider(path, &why));
    CHECK(why == "not a package");
    std::filesystem::remove(path);
}
