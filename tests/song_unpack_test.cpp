// Checks a song downloaded in a zip (src/Net/song_unpack.cpp): which packages
// are taken and what they're called, which band3 knows a download by.

#include <doctest/doctest.h>
#include "drop_builder.h"
#include "src/Content/package_scan.h"
#include "src/Net/song_unpack.h"
#include "test_zip.h"

using namespace band3::rhythmverse;
using namespace drop_test;
using test_zip::File;
using test_zip::StoredZip;

TEST_CASE("a zip's packages go where the download would, the first by the download's name") {
    TempFolder temp;
    const std::string b = SongPackage(2, {{102, "B"}});
    Write(temp / "x_1.part", StoredZip({{"b_rb3con", b},
                                        {"readme.txt", "hello"},
                                        {"a_rb3con", SongPackage(1, {{101, "A"}})},
                                        // the same song for another setup
                                        {"z/a2_rb3con", SongPackage(3, {{101, "A"}})},
                                        {"save", AnyPackage(4, "", "save.dat", "scores")},
                                        {"../out", SongPackage(5, {{105, "Out"}})}}));
    CHECK(LooksLikeZip(Read(temp / "x_1.part")));
    const Unpacked unpacked = UnpackSongs(temp / "x_1.part", temp / "x_1");
    CHECK(unpacked.error.empty());
    CHECK(unpacked.files == std::vector<fs::path>{temp / "x_1", temp / "x_1_2"});
    CHECK(Read(temp / "x_1_2") == b);
    CHECK_FALSE(fs::exists(temp / "x_1.unpacked.part"));
    CHECK_FALSE(fs::exists(temp / "x_1_3"));
}

TEST_CASE("an update's packages wait beside the ones they're for") {
    TempFolder temp;
    Write(temp / "x_1", "old");
    Write(temp / "x.zip", StoredZip({{"a", SongPackage(1, {{101, "A"}})}, {"b", SongPackage(2, {{102, "B"}})}}));
    const Unpacked unpacked = UnpackSongs(temp / "x.zip", temp / "x_1.pending");
    CHECK(unpacked.files == std::vector<fs::path>{temp / "x_1.pending", temp / "x_1_2.pending"});
    CHECK(Read(temp / "x_1") == "old");
    // the next scan puts them in place, the second where nothing was
    CHECK(band3::content::ApplyPendingUpdate(temp / "x_1.pending").empty());
    CHECK(band3::content::ApplyPendingUpdate(temp / "x_1_2.pending").empty());
    CHECK(fs::exists(temp / "x_1_2"));
    CHECK(Read(temp / "x_1") != "old");
}

TEST_CASE("a zip with a song that can't be unpacked, or stopped before its last, gives none of them") {
    TempFolder temp;
    const File a{"a", SongPackage(1, {{101, "A"}})};
    File bad{"b", SongPackage(2, {{102, "B"}})};
    Write(temp / "good.zip", StoredZip({a, bad}));
    bad.crc = 1;
    Write(temp / "bad.zip", StoredZip({a, bad}));
    const auto nothing_left = [&] {
        for (const char* name : {"x", "x_2", "x.unpacked.part", "x_2.unpacked.part"}) {
            CAPTURE(name);
            CHECK_FALSE(fs::exists(temp / name));
        }
    };
    const Unpacked broken = UnpackSongs(temp / "bad.zip", temp / "x");
    CHECK(broken.files.empty());
    CHECK_FALSE(broken.error.empty());
    nothing_left();
    // stopped once the first is unpacked
    const Unpacked stopped =
        UnpackSongs(temp / "good.zip", temp / "x", [&] { return fs::exists(temp / "x.unpacked.part"); });
    CHECK(stopped.files.empty());
    CHECK(stopped.error == "stopped");
    nothing_left();
    CHECK(UnpackSongs(temp / "good.zip", temp / "x").files.size() == 2);
}

TEST_CASE("a zip without a song says so, and nothing's left of one that breaks") {
    TempFolder temp;
    Write(temp / "a.zip", StoredZip({{"song.ini", "x"}, {"a.txt", "x"}}));
    CHECK(UnpackSongs(temp / "a.zip", temp / "x").error == "there's no Xbox 360 song in the zip");
    Write(temp / "b.zip", "PK\x03\x04 cut short");
    CHECK(UnpackSongs(temp / "b.zip", temp / "x").error.starts_with("the zip can't be read: "));
    File locked{"a", SongPackage(1, {{101, "A"}})};
    locked.flags = 1;
    Write(temp / "c.zip", StoredZip({locked}));
    CHECK(UnpackSongs(temp / "c.zip", temp / "x").error == "it's locked with a password");
    File bad{"a", SongPackage(1, {{101, "A"}})};
    bad.crc = 1;
    Write(temp / "d.zip", StoredZip({bad}));
    CHECK_FALSE(UnpackSongs(temp / "d.zip", temp / "x").error.empty());
    Write(temp / "e.zip", StoredZip({{"a", SongPackage(1, {{101, "A"}})}}));
    CHECK(UnpackSongs(temp / "e.zip", temp / "x", [] { return true; }).error == "stopped");
    CHECK_FALSE(fs::exists(temp / "x"));
    CHECK_FALSE(fs::exists(temp / "x.unpacked.part"));
}
