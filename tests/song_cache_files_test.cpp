// Checks the song cache's files (src/Game/song_cache_files.cpp): which packages
// are song caches; that a song cache package missing its cache file, or with one
// cut short, which the game fails to read and never writes again, gets back the
// copy kept of it, or else the empty cache a new profile starts with; and when
// that copy is made.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "src/Game/song_cache_files.h"

namespace fs = std::filesystem;
using namespace band3::song_cache;

namespace {

struct TempRoot {
    fs::path path;
    TempRoot() {
        path = fs::temp_directory_path() / "band3_song_cache_test";
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::vector<char> Contents(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}

TEST_CASE("songcache and rbdxcache are song caches") {
    CHECK(IsSongCache("songcache"));
    CHECK(IsSongCache("rbdxcache"));
    CHECK_FALSE(IsSongCache("band3"));
    CHECK_FALSE(IsSongCache("globaloptions"));
}

TEST_CASE("a song cache package without its file gets the empty cache") {
    TempRoot root;
    const fs::path package = root.path / "B13EBABEBABEBABE" / "45410914" / "00000001" / "rbdxcache";
    fs::create_directories(package);

    const auto written = RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(written.size() == 1);
    CHECK(written[0].cache == package / "rbdxcache");
    CHECK_FALSE(written[0].from_backup);
    // what the game writes for a new profile: format 13, no songs
    std::vector<char> expected(32, 0);
    expected[0] = 0x0d;
    CHECK(Contents(package / "rbdxcache") == expected);
}

TEST_CASE("a song cache with its file is left alone") {
    TempRoot root;
    const fs::path package = root.path / "B13EBABEBABEBABE" / "45410914" / "00000001" / "rbdxcache";
    fs::create_directories(package);
    // a cache with songs, past the empty one's 32 bytes
    const std::string songs = std::string(1, '\x0d') + std::string(63, 's');
    std::ofstream(package / "rbdxcache", std::ios::binary) << songs;

    CHECK(RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache").empty());
    CHECK(Contents(package / "rbdxcache") == std::vector<char>(songs.begin(), songs.end()));
}

TEST_CASE("every profile folder is looked in, and no package is fine") {
    TempRoot root;
    const fs::path empty = root.path / "E000000000000001" / "45410914" / "00000001" / "songcache";
    fs::create_directories(empty);
    fs::create_directories(root.path / "E000000000000002" / "45410914");
    fs::create_directories(root.path / "cache");

    const auto written = RestoreMissingCaches(root.path, "45410914", "00000001", "songcache");
    CHECK(written.size() == 1);
    CHECK(fs::is_regular_file(empty / "songcache"));
    // no package: the game makes one, and its first cache, itself
    CHECK_FALSE(fs::exists(root.path / "E000000000000002" / "45410914" / "00000001"));
    CHECK(RestoreMissingCaches(root.path / "missing", "45410914", "00000001", "songcache").empty());
}

TEST_CASE("a song cache cut short gets the empty cache, and a whole one is kept") {
    TempRoot root;
    const fs::path package = root.path / "B13EBABEBABEBABE" / "45410914" / "00000001" / "rbdxcache";
    fs::create_directories(package);
    // 2026-11-27: the Deck froze while the game rewrote it, leaving 0 bytes,
    // and every start after scanned the whole library
    std::ofstream(package / "rbdxcache", std::ios::binary).close();
    REQUIRE(fs::file_size(package / "rbdxcache") == 0);

    const auto written = RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(written.size() == 1);
    std::vector<char> expected(32, 0);
    expected[0] = 0x0d;
    CHECK(Contents(package / "rbdxcache") == expected);
    // the empty cache itself is whole: left alone from then on
    CHECK(RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache").empty());

    // shorter than the empty cache is cut short too
    std::ofstream(package / "rbdxcache", std::ios::binary) << std::string(31, '\x0d');
    CHECK(RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache").size() == 1);
    CHECK(Contents(package / "rbdxcache") == expected);
}

namespace {

// a profile's rbdxcache package under `root`, and its cache file
struct Package {
    fs::path dir, cache;
    Package(const fs::path& root, const char* profile = "B13EBABEBABEBABE") {
        dir = root / profile / "45410914" / "00000001" / "rbdxcache";
        fs::create_directories(dir);
        cache = dir / "rbdxcache";
    }
};

void Write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

std::vector<char> Bytes(const std::string& s) { return {s.begin(), s.end()}; }

// a cache with songs: format 13, then more than the empty cache's 32 bytes
std::string Songs(char fill, size_t n = 100) { return std::string(1, '\x0d') + std::string(n, fill); }

}

TEST_CASE("a copy is kept of a cache with songs, not of an empty one") {
    TempRoot root;
    const Package p(root.path);
    const fs::path backup = BackupPath(root.path, "B13EBABEBABEBABE", "45410914", "00000001",
                                       "rbdxcache");
    CHECK(backup == root.path / "song_cache_backup" / "B13EBABEBABEBABE" / "45410914" /
                        "00000001" / "rbdxcache");

    // the empty cache (a new profile's) has nothing worth keeping
    std::vector<char> empty(32, 0);
    empty[0] = 0x0d;
    Write(p.cache, std::string(empty.begin(), empty.end()));
    CHECK(BackUpCaches(root.path, "45410914", "00000001", "rbdxcache").empty());
    CHECK_FALSE(fs::exists(backup));

    Write(p.cache, Songs('a'));
    const auto written = BackUpCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(written.size() == 1);
    CHECK(written[0] == backup);
    CHECK(Contents(backup) == Bytes(Songs('a')));
    CHECK_FALSE(fs::exists(backup.string() + ".tmp"));
    // unchanged: not copied again
    CHECK(BackUpCaches(root.path, "45410914", "00000001", "rbdxcache").empty());

    // rewritten with more songs: copied again
    Write(p.cache, Songs('b', 200));
    CHECK(BackUpCaches(root.path, "45410914", "00000001", "rbdxcache").size() == 1);
    CHECK(Contents(backup) == Bytes(Songs('b', 200)));
}

TEST_CASE("a cache cut short gets back the copy kept of it") {
    TempRoot root;
    const Package p(root.path);
    Write(p.cache, Songs('a'));
    REQUIRE(BackUpCaches(root.path, "45410914", "00000001", "rbdxcache").size() == 1);

    // 2026-11-27: the Deck froze as the game rewrote it, leaving 0 bytes
    Write(p.cache, "");
    const auto restored = RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(restored.size() == 1);
    CHECK(restored[0].cache == p.cache);
    CHECK(restored[0].from_backup);
    CHECK(Contents(p.cache) == Bytes(Songs('a')));
    CHECK_FALSE(fs::exists(p.cache.string() + ".tmp"));

    // and a missing one too
    fs::remove(p.cache);
    CHECK(RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache").at(0).from_backup);
    CHECK(Contents(p.cache) == Bytes(Songs('a')));
    // a whole cache is left alone
    CHECK(RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache").empty());
}

TEST_CASE("each profile gets back its own copy, and one without a copy the empty cache") {
    TempRoot root;
    const Package mine(root.path, "B13EBABEBABEBABE");
    const Package other(root.path, "E000000000000001");
    Write(mine.cache, Songs('m'));
    Write(other.cache, Songs('o'));
    REQUIRE(BackUpCaches(root.path, "45410914", "00000001", "rbdxcache").size() == 2);
    const Package third(root.path, "E000000000000002");

    Write(mine.cache, "");
    Write(other.cache, "");
    Write(third.cache, "");
    const auto restored = RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache");
    CHECK(restored.size() == 3);
    CHECK(Contents(mine.cache) == Bytes(Songs('m')));
    CHECK(Contents(other.cache) == Bytes(Songs('o')));
    std::vector<char> empty(32, 0);
    empty[0] = 0x0d;
    CHECK(Contents(third.cache) == empty);
}

TEST_CASE("a copy cut short itself isn't put back") {
    TempRoot root;
    const Package p(root.path);
    Write(BackupPath(root.path, "B13EBABEBABEBABE", "45410914", "00000001", "rbdxcache"), "");
    const auto restored = RestoreMissingCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(restored.size() == 1);
    CHECK_FALSE(restored[0].from_backup);
    CHECK(fs::file_size(p.cache) == 32);
}

TEST_CASE("a cache the game wrote is flushed, and nothing else") {
    TempRoot root;
    const Package p(root.path);
    // no cache file yet, or an empty one: nothing to flush
    CHECK(SyncCaches(root.path, "45410914", "00000001", "rbdxcache").empty());
    Write(p.cache, Songs('a'));
    const auto synced = SyncCaches(root.path, "45410914", "00000001", "rbdxcache");
    REQUIRE(synced.size() == 1);
    CHECK(synced[0] == p.cache);
    CHECK(Contents(p.cache) == Bytes(Songs('a')));
    CHECK(SyncCaches(root.path, "45410914", "00000001", "songcache").empty());
}
