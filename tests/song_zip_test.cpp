// Checks zips from anybody (src/Content/song_zip.cpp): names that point
// somewhere are refused, others made safe, and what a zip says of itself isn't
// trusted.

#include <doctest/doctest.h>
#include "drop_builder.h"
#include "src/Content/song_zip.h"
#include "test_zip.h"

using namespace band3::content;
using namespace drop_test;
using test_zip::File;
using test_zip::StoredZip;

namespace {

std::string WhyNot(std::string_view name, std::optional<uint32_t> mode = std::nullopt) {
    band3::zip::Entry entry;
    entry.name = name;
    entry.unix_mode = mode;
    return song_zip::WhyRefused(entry);
}

}  // namespace

TEST_CASE("a zip's names that point anywhere are refused") {
    CHECK(WhyNot("song/song.ini").empty());
    CHECK(WhyNot("a song... (live)/song.ini").empty());
    CHECK(WhyNot("a\\b\\song.ini").empty());
    for (const char* name : {"/song.ini", "\\song.ini", "\\\\server\\share\\a", "C:/song.ini", "C:song.ini", "../a", "a/../../b",
                             "a\\..\\b", "a/.. /b", "..", "a:stream", "a/b\nc", "a\x7f", "CON", "a/nul.txt",
                             "aux/song.ini", "com1.mid", "a/LPT9 .txt", "conout$", ""}) {
        CAPTURE(name);
        CHECK_FALSE(WhyNot(name).empty());
    }
    CHECK_FALSE(WhyNot("song", 0120777u).empty());  // a link
    CHECK(WhyNot("song", 0100644u).empty());
}

TEST_CASE("a name is made one Windows and Linux both take") {
    CHECK(song_zip::SafeFileName("Artist - Song") == "Artist - Song");
    CHECK(song_zip::SafeFileName("What?! <live> \"x\"|*") == "What_! _live_ _x___");
    CHECK(song_zip::SafeFileName("Song...") == "Song");
    CHECK(song_zip::SafeFileName(" Song. . ") == "Song");
    CHECK(song_zip::SafeFileName("...") == "song");
    CHECK(song_zip::SafeFileName("") == "song");
    CHECK(song_zip::SafeFileName("nul.ogg") == "_nul.ogg");
    CHECK(song_zip::SafeFileName("a/b\\c") == "a_b_c");
    CHECK(song_zip::SafeFileName("x.part") == "x.part_");
    CHECK(song_zip::SafeFileName("x.PENDING") == "x.PENDING_");
    CHECK(song_zip::SafeFileName("Bj\xc3\xb6rk") == "Bj\xc3\xb6rk");
    CHECK(song_zip::SafeFileName("Bj\x94rk") == "Bj_rk");  // code page 437
    CHECK(song_zip::SafeFileName("\xed\xa0\x80") == "___");  // half a pair
    const std::string longest = song_zip::SafeFileName(std::string(400, 'a') + ".sng");
    CHECK(longest.size() == 150);
    CHECK(longest.ends_with(".sng"));
}

TEST_CASE("a name is cut between characters") {
    CHECK(song_zip::LimitName("abc", 5) == "abc");
    CHECK(song_zip::LimitName("abcdefgh.sng", 8) == "abcd.sng");
    CHECK(song_zip::LimitName("aa\xc3\xb6\xc3\xb6", 5) == "aa\xc3\xb6");
}

TEST_CASE("a zip's bad entries are left out and the rest listed") {
    TempFolder temp;
    Write(temp / "a.zip", StoredZip({{"../evil", "x"},
                                     {"song/", ""},
                                     {"song/song.ini", "ini"},
                                     {"__MACOSX/song/._song.ini", "x"},
                                     {"song/b\x94.ogg", "ogg"},
                                     {"link", "target", 0, 0, {}, {}, 0120777u}}));
    std::string error;
    const auto listing = song_zip::List(temp / "a.zip", &error);
    REQUIRE(listing);
    REQUIRE(listing->files.size() == 2);
    CHECK(listing->files[0].folder == "song");
    CHECK(listing->files[0].name == "song.ini");
    CHECK(listing->files[1].name == "b_.ogg");
    CHECK(listing->refused == 2);
    CHECK(listing->refused_why == "a path out of the zip");
    CHECK(song_zip::Peek(temp / "a.zip", listing->files[0].entry, 2) == "in");
}

TEST_CASE("an entry that can't be unpacked doesn't fail the zip") {
    TempFolder temp;
    Write(temp / "a.zip", StoredZip({{"locked", "x", 1}, {"odd", "x", 0, 14}, {"fine", "data"}}));
    CHECK_FALSE(band3::zip::ListFile(temp / "a.zip"));
    const auto listing = song_zip::List(temp / "a.zip", nullptr);
    REQUIRE(listing);
    REQUIRE(listing->files.size() == 3);
    song_zip::Budget budget;
    CHECK(song_zip::Extract(temp / "a.zip", listing->files[0].entry, temp / "out", budget) == "it's locked with a password");
    CHECK_FALSE(song_zip::Extract(temp / "a.zip", listing->files[1].entry, temp / "out", budget).empty());
    CHECK_FALSE(fs::exists(temp / "out"));
    CHECK(song_zip::Extract(temp / "a.zip", listing->files[2].entry, temp / "out", budget).empty());
    CHECK(Read(temp / "out") == "data");
}

TEST_CASE("a zip can't unpack to more than it says, nor past the limit") {
    TempFolder temp;
    // the header says 4 bytes for what's 10; the data after them is another entry
    Write(temp / "short.zip", StoredZip({{"a", "0123456789", 0, 0, band3::zip::Crc32("0123456789"), 4u}}));
    auto listing = song_zip::List(temp / "short.zip", nullptr);
    REQUIRE(listing);
    song_zip::Budget budget;
    CHECK_FALSE(song_zip::Extract(temp / "short.zip", listing->files[0].entry, temp / "out", budget).empty());
    CHECK_FALSE(fs::exists(temp / "out"));

    // deflated: 1000 zeros, said to be 11
    std::string zip = StoredZip({{"a", std::string("\x63\x60\x18\x05\xa3\x60\x14\x0c\x77\x00\x00", 11), 0, 8}});
    Write(temp / "bomb.zip", zip);
    listing = song_zip::List(temp / "bomb.zip", nullptr);
    REQUIRE(listing);
    CHECK(song_zip::Extract(temp / "bomb.zip", listing->files[0].entry, temp / "out", budget) == "it's more than its size");
    CHECK_FALSE(fs::exists(temp / "out"));

    Write(temp / "two.zip", StoredZip({{"a", "12345"}, {"b", "12345"}}));
    listing = song_zip::List(temp / "two.zip", nullptr);
    REQUIRE(listing);
    budget.left = 8;
    CHECK(song_zip::Extract(temp / "two.zip", listing->files[0].entry, temp / "out", budget).empty());
    CHECK(budget.left == 3);
    CHECK(song_zip::Extract(temp / "two.zip", listing->files[1].entry, temp / "out2", budget) ==
          "the zip unpacks to too much");
    CHECK_FALSE(fs::exists(temp / "out2"));
}

TEST_CASE("unpacking stops when asked to, leaving nothing") {
    TempFolder temp;
    Write(temp / "a.zip", StoredZip({{"a", "12345"}}));
    const auto listing = song_zip::List(temp / "a.zip", nullptr);
    REQUIRE(listing);
    song_zip::Budget budget;
    CHECK(song_zip::Extract(temp / "a.zip", listing->files[0].entry, temp / "out", budget, [] { return true; }) == "stopped");
    CHECK_FALSE(fs::exists(temp / "out"));
}
