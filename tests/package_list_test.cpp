// Checks the list of packages band3 gives the game and the copies it leaves
// out (src/Content/package_list.cpp).

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "src/Content/package_list.h"

namespace fs = std::filesystem;
using namespace band3::content;

namespace {

Package Pack(const fs::path& path, std::string content_id) {
    Package package;
    package.path = path;
    package.header.content_id = std::move(content_id);
    return package;
}

}

TEST_CASE("packages added after the scan are listed, and found by content ID") {
    PackageList list;
    list.Assign({Pack("songs/a", "AA")}, {});
    const auto added = list.Add({Pack("songs/b", "BB"), Pack("songs/c", "CC")});
    REQUIRE(added.size() == 2);
    CHECK(added[0]->path == fs::path("songs/b"));
    CHECK(list.packages().size() == 3);
    REQUIRE(list.Find("BB"));
    CHECK(list.Find("BB") == added[0]);
    CHECK(list.Find("DD") == nullptr);
    CHECK(list.dropped().empty());
}

TEST_CASE("a file two threads read at once is added once, and isn't a copy of itself") {
    PackageList list;
    list.Assign({}, {});
    CHECK(list.Add({Pack("songs/new", "AA")}).size() == 1);
    CHECK(list.Add({Pack("songs/new", "AA")}).empty());
    // nor twice in one go
    CHECK(list.Add({Pack("songs/other", "BB"), Pack("songs/other", "BB")}).size() == 1);
    CHECK(list.packages().size() == 2);
    CHECK(list.dropped().empty());
}

TEST_CASE("a copy the scan left out is known, and isn't left out again") {
    PackageList list;
    list.Assign({Pack("songs/a", "AA")}, {{"songs/copy", "songs/a"}});
    CHECK(list.Knows("songs/a"));
    CHECK(list.Knows("songs/copy"));
    CHECK_FALSE(list.Knows("songs/b"));
    CHECK(list.Add({Pack("songs/a", "AA"), Pack("songs/copy", "AA")}).empty());
    CHECK(list.dropped().size() == 1);
}

TEST_CASE("another file of a listed package is left out as its copy, once") {
    PackageList list;
    list.Assign({Pack("songs/a", "AA")}, {});
    CHECK(list.Add({Pack("songs/copy", "AA")}).empty());
    CHECK(list.Add({Pack("songs/copy", "AA")}).empty());
    REQUIRE(list.dropped().size() == 1);
    CHECK(list.dropped()[0].path == fs::path("songs/copy"));
    CHECK(list.dropped()[0].kept == fs::path("songs/a"));
    CHECK(list.packages().size() == 1);
}

TEST_CASE("the listed file by another path isn't a copy of it") {
    const fs::path root = fs::temp_directory_path() / "band3_package_list_test";
    fs::remove_all(root);
    fs::create_directories(root / "songs");
    std::ofstream(root / "songs" / "a") << "x";
    PackageList list;
    list.Assign({Pack(root / "songs" / "a", "AA")}, {});
    CHECK(list.Add({Pack(root / "songs" / ".." / "songs" / "a", "AA")}).empty());
    CHECK(list.dropped().empty());
    fs::remove_all(root);
}
