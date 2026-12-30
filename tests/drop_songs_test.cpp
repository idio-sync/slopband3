// Checks what a drop on band3's window becomes (src/Content/drop_songs.cpp,
// drop_messages.cpp, drop_batch.h), with songs made up in temporary folders.

#include <doctest/doctest.h>
#include <algorithm>
#include "drop_builder.h"
#include "src/Content/clonehero_songs.h"
#include "src/Content/drop_batch.h"
#include "src/Content/drop_songs.h"
#include "src/Content/package_scan.h"
#include "src/Content/song_zip.h"
#include "test_zip.h"

using namespace band3::content;
using namespace band3::content::drop;
using namespace drop_test;
using test_zip::File;
using test_zip::StoredZip;

namespace {

struct Player {
    TempFolder temp;
    Library library;
    Places places;
    int asked_library = 0;
    Player() {
        places.content_folders = {temp / "songs"};
        places.user_data = temp / "user";
        places.library = [this] {
            asked_library++;
            return library;
        };
        fs::create_directories(temp / "songs");
    }
    Report Drop(const std::vector<fs::path>& dropped, Choice choice = Choice::kAsk) {
        return AddDrop(dropped, choice, places);
    }
    fs::path Added(std::string_view name) const { return temp / "songs" / "added" / U8(name); }
    // what's in `added`, by name
    std::vector<std::string> Names() const {
        std::vector<std::string> names;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(temp / "songs" / "added", ec)) {
            names.push_back(song_zip::Utf8(entry.path().filename()));
        }
        std::ranges::sort(names);
        return names;
    }
};

using Names = std::vector<std::string>;

std::vector<File> ZipFolder(const std::string& folder, std::string_view what) {
    std::vector<File> files;
    for (const auto& [name, text] : CloneHeroFiles(what)) files.push_back({folder + name, text});
    return files;
}

}  // namespace

TEST_CASE("a dropped package is copied, whatever it's called") {
    Player p;
    const std::string bytes = SongPackage(1, {{101, "One"}, {102, "Two"}});
    Write(p.temp / "from" / "a_rb3con", bytes);
    Write(p.temp / "from" / U8("B\xc3\xb6lt.txt"), SongPackage(2, {{103, "Three"}}, 2));
    const Report report = p.Drop({p.temp / "from" / "a_rb3con", p.temp / "from" / U8("B\xc3\xb6lt.txt")});
    CHECK(report.added == 3);
    CHECK(report.names == Names{"One", "Two", "Three"});
    CHECK(report.failed == 0);
    CHECK(p.Names() == Names{"B\xc3\xb6lt.txt", "a_rb3con"});
    CHECK(Read(p.Added("a_rb3con")) == bytes);
    REQUIRE(report.packages.size() == 2);
    CHECK(report.packages[0] == p.Added("a_rb3con"));
    // the original's still there
    CHECK(Read(p.temp / "from" / "a_rb3con") == bytes);
    // and the content scan reads it where it is now
    CHECK(ReadPackage(report.packages[0], kRb3TitleIds).has_value());
}

TEST_CASE("Clone Hero songs are copied, only the files they're made of") {
    Player p;
    WriteCloneHero(p.temp / "from" / "Band - Song", "one");
    Write(p.temp / "from" / "Band - Song" / "video.mp4", "a film");
    Write(p.temp / "from" / "Band - Song" / "Album.PNG", "art");
    Write(p.temp / "from" / "Other.sng", "SNGPKG other");
    Write(p.temp / "from" / "renamed.bin", "SNGPKG renamed");
    const Report report = p.Drop({p.temp / "from" / "Band - Song", p.temp / "from" / "Other.sng", p.temp / "from" / "renamed.bin"});
    CHECK(report.added == 0);
    CHECK(report.converting == 3);
    CHECK(report.names == Names{"Band - Song", "Other", "renamed.bin"});
    CHECK(p.Names() == Names{"Band - Song", "Other.sng", "renamed.bin.sng"});
    CHECK(Read(p.Added("Band - Song") / "song.ini") == "[song]\nname=one");
    CHECK(fs::exists(p.Added("Band - Song") / "Album.PNG"));
    CHECK_FALSE(fs::exists(p.Added("Band - Song") / "video.mp4"));
    // the look for Clone Hero songs finds them
    CHECK(clonehero::FindSongs(p.places.content_folders, {}).size() == 3);
}

TEST_CASE("a mixed drop takes the songs out of folders and zips") {
    Player p;
    Write(p.temp / "from" / "deep" / "er" / "pkg", SongPackage(1, {{101, "One"}}));
    WriteCloneHero(p.temp / "from" / "deep" / "Song", "folder");
    std::vector<File> files = ZipFolder("Pack/Zipped Song/", "zipped");
    files.push_back({"Pack/readme.txt", "hello"});
    files.push_back({"pkg2", SongPackage(2, {{102, "Two"}})});
    files.push_back({"inner.zip", StoredZip({{"pkg3", SongPackage(3, {{103, "Three"}})},
                                             {"again.zip", StoredZip({{"pkg4", SongPackage(4, {{104, "Four"}})}})}})});
    Write(p.temp / "songs.zip", StoredZip(files));
    Write(p.temp / "one.zip", StoredZip(ZipFolder("", "root")));
    const Report report = p.Drop({p.temp / "from", p.temp / "songs.zip", p.temp / "one.zip"});
    CHECK(report.added == 3);
    CHECK(report.converting == 3);
    CHECK(report.failed == 0);
    CHECK(report.nothing_in.empty());
    // a zip whose root is the song gives it the zip's name
    CHECK(p.Names() == Names{"Song", "Zipped Song", "one", "pkg", "pkg2", "pkg3"});
    CHECK(Read(p.Added("one") / "song.ogg") == "audio of root");
}

TEST_CASE("half downloads and a drive's deleted files are left alone") {
    Player p;
    Write(p.temp / "from" / "$RECYCLE.BIN" / "gone", SongPackage(1, {{101, "Gone"}}));
    Write(p.temp / "from" / "half.part", SongPackage(2, {{102, "Half"}}));
    Write(p.temp / "from" / "whole", SongPackage(3, {{103, "Whole"}}));
    CHECK(p.Drop({p.temp / "from"}).names == Names{"Whole"});
    CHECK(p.Drop({p.temp / "from" / "half.part"}).nothing_in == Names{"half.part"});
}

TEST_CASE("the same content ID is already in the library, wherever it is") {
    Player p;
    p.library.packages[ContentId(1)] = {p.temp / "songs" / "x", 2};
    Write(p.temp / "a", SongPackage(1, {{101, "One"}, {102, "Two"}}));
    Write(p.temp / "a.zip", StoredZip({{"a", SongPackage(1, {{101, "One"}, {102, "Two"}})}}));
    const Report file = p.Drop({p.temp / "a"});
    CHECK(file.already == 2);
    CHECK(file.added == 0);
    CHECK(p.Drop({p.temp / "a.zip"}).already == 2);
    CHECK(p.Names().empty());
}

TEST_CASE("a package of songs the library has by ID is another version; one with a new song is taken") {
    Player p;
    p.library.song_ids = {101, 102};
    Write(p.temp / "old", SongPackage(1, {{101, "One"}, {102, "Two"}}));
    Write(p.temp / "new", SongPackage(2, {{101, "One"}, {103, "Three"}}));
    Write(p.temp / "old.zip", StoredZip({{"z", SongPackage(3, {{102, "Two"}})}}));
    const Report report = p.Drop({p.temp / "old", p.temp / "new", p.temp / "old.zip"});
    CHECK(report.versions == 3);
    CHECK(report.added == 2);
    CHECK(p.Names() == Names{"new"});
    // a song without an ID can't be told from another
    Write(p.temp / "none", SongPackage(4, {{0, "Zero"}}));
    CHECK(p.Drop({p.temp / "none"}).added == 1);
}

TEST_CASE("the same song twice in a drop is copied once") {
    Player p;
    Write(p.temp / "a", SongPackage(1, {{101, "One"}}));
    Write(p.temp / "a.zip", StoredZip({{"b", SongPackage(1, {{101, "One"}})}}));
    Write(p.temp / "other", SongPackage(2, {{101, "One"}}));
    WriteCloneHero(p.temp / "ch" / "Song", "x");
    std::vector<File> files = ZipFolder("Song/", "x");
    Write(p.temp / "ch.zip", StoredZip(files));
    const Report report =
        p.Drop({p.temp / "a", p.temp / "a.zip", p.temp / "other", p.temp / "ch", p.temp / "ch.zip"});
    CHECK(report.added == 1);
    CHECK(report.versions == 1);
    CHECK(report.converting == 1);
    CHECK(p.Names() == Names{"Song", "a"});
}

TEST_CASE("a Clone Hero song dropped again is already there; another by its name is numbered") {
    Player p;
    WriteCloneHero(p.temp / "one" / "Song", "one");
    WriteCloneHero(p.temp / "two" / "Song", "two");
    Write(p.temp / "one" / "A.sng", "SNGPKG 1");
    Write(p.temp / "two" / "A.sng", "SNGPKG 2");
    CHECK(p.Drop({p.temp / "one"}).converting == 2);
    CHECK(p.Drop({p.temp / "two"}).converting == 2);
    CHECK(p.Names() == Names{"A (2).sng", "A.sng", "Song", "Song (2)"});
    for (const char* from : {"one", "two"}) {
        const Report again = p.Drop({p.temp / from});
        CHECK(again.already == 2);
        CHECK(again.converting == 0);
    }
    Write(p.temp / "z.zip", StoredZip(ZipFolder("Song/", "two")));
    CHECK(p.Drop({p.temp / "z.zip"}).already == 1);
    CHECK(Read(p.Added("Song") / "notes.chart") == "chart of one");
    CHECK(Read(p.Added("Song (2)") / "notes.chart") == "chart of two");
}

TEST_CASE("nothing's overwritten: a package by a name that's taken is numbered") {
    Player p;
    Write(p.Added("song"), "something else");
    Write(p.temp / "song", SongPackage(1, {{101, "One"}}));
    CHECK(p.Drop({p.temp / "song"}).added == 1);
    CHECK(p.Names() == Names{"song", "song (2)"});
    CHECK(Read(p.Added("song")) == "something else");
}

TEST_CASE("songs in a content folder are taken in where they are") {
    Player p;
    Write(p.temp / "songs" / "mine" / "pkg", SongPackage(1, {{101, "One"}}));
    Write(p.temp / "songs" / "mine" / "listed", SongPackage(2, {{102, "Two"}}));
    WriteCloneHero(p.temp / "songs" / "mine" / "Song", "x");
    p.library.packages[ContentId(2)] = {p.temp / "songs" / "mine" / "listed", 1};
    // its song IDs don't matter: nothing's copied
    p.library.song_ids = {101, 102};
    // an upper folder's name, spelled another way
    const Report report = p.Drop({p.temp / "songs" / "." / "mine"});
    CHECK(report.added == 1);
    CHECK(report.already == 1);
    CHECK(report.converting == 1);
    CHECK(p.Names().empty());
    REQUIRE(report.packages.size() == 1);
    CHECK(fs::equivalent(report.packages[0], p.temp / "songs" / "mine" / "pkg"));

    // one converted already is in the library
    const auto found = clonehero::FindSongs(p.places.content_folders, {});
    REQUIRE(found.size() == 1);
    clonehero::Manifest manifest;
    clonehero::ManifestEntry entry;
    entry.size = found[0].size;
    entry.mtime = found[0].mtime;
    entry.status = "built";
    entry.package = "songs/ch_x.stfs";
    entry.recipe_version = clonehero::kCloneHeroRecipeVersion;
    manifest.songs[clonehero::SourceKey(found[0].source)] = entry;
    Write(clonehero::SongsFolder(p.places.user_data) / "ch_x.stfs", "x");
    REQUIRE(clonehero::WriteManifest(p.places.user_data, manifest).empty());
    const Report again = p.Drop({p.temp / "songs" / "mine" / "Song"});
    CHECK(again.already == 1);
    CHECK(again.converting == 0);
}

TEST_CASE("a save isn't a song, and other files say where they go") {
    Player p;
    Write(p.temp / "save", AnyPackage(1, "", "save.dat", "the player's scores"));
    Write(p.temp / "tu", AnyPackage(2, "", "default.xexp", "x", 0xB0000));
    Write(p.temp / "god", AnyPackage(3, "", "x", "x", 0x7000));
    Write(p.temp / "a.rar", "Rar!\x1a\x07 songs");
    Write(p.temp / "game" / "default.xex", "XEX2");
    Write(p.temp / "Rock Band 3.iso", "x");
    Write(p.temp / "song_ps3", "x");
    Write(p.temp / "song_wii", "x");
    Write(p.temp / "photo.jpg", "x");
    const auto others = [&](std::string_view name) {
        const Report report = p.Drop({p.temp / name});
        CHECK(report.added == 0);
        CHECK(report.nothing_in.empty());
        REQUIRE(report.others.size() == 1);
        CHECK(report.others.begin()->second == (name == "game" ? "default.xex" : name));
        return report.others.begin()->first;
    };
    CHECK(others("save") == Other::kSave);
    CHECK(others("tu") == Other::kGameVersion);
    CHECK(others("god") == Other::kDiscImage);
    CHECK(others("a.rar") == Other::kArchive);
    CHECK(others("game") == Other::kGameVersion);
    CHECK(others("Rock Band 3.iso") == Other::kDiscImage);
    CHECK(others("song_ps3") == Other::kPs3);
    CHECK(others("song_wii") == Other::kWii);
    CHECK(p.Drop({p.temp / "photo.jpg"}).nothing_in == Names{"photo.jpg"});
    // the same in a zip
    Write(p.temp / "save.zip", StoredZip({{"save", AnyPackage(1, "", "save.dat", "scores")}}));
    CHECK(p.Drop({p.temp / "save.zip"}).others.contains(Other::kSave));
    Write(p.temp / "deluxe.zip", StoredZip({{"gen/main_xbox_3.ark", "x"}, {"default.xexp", "x"}}));
    CHECK(p.Drop({p.temp / "deluxe.zip"}).others.contains(Other::kGameVersion));
    Write(p.temp / "text.zip", StoredZip({{"readme.txt", "x"}}));
    CHECK(p.Drop({p.temp / "text.zip"}).nothing_in == Names{"text.zip"});
    CHECK(p.Names().empty());
    // nobody's library was read for them
    CHECK(p.asked_library <= 1);
}

TEST_CASE("a hostile zip writes nothing outside, and its songs still come") {
    Player p;
    std::vector<File> files = ZipFolder("Good/", "good");
    files.push_back({"../../evil_rb3con", SongPackage(1, {{101, "Evil"}})});
    files.push_back({"C:/evil", SongPackage(2, {{102, "Evil"}})});
    for (const auto& file : ZipFolder("../Bad/", "bad")) files.push_back(file);
    for (const auto& file : ZipFolder("Locked/", "locked")) {
        files.push_back(file);
        files.back().flags = 1;
    }
    // two names Windows takes for one
    files.push_back({"Good/SONG.OGG", "another"});
    // a name in an old code page
    for (const auto& file : ZipFolder("Bj\x94rk/", "odd")) files.push_back(file);
    // its size a lie
    File lie{"lie_rb3con", SongPackage(5, {{105, "Lie"}})};
    lie.crc = band3::zip::Crc32(lie.data);
    lie.size = uint32_t(lie.data.size() - 0x800);
    files.push_back(lie);
    Write(p.temp / "a.zip", StoredZip(files));
    const Report report = p.Drop({p.temp / "a.zip"});
    CHECK(report.converting == 2);
    CHECK(report.added == 0);
    CHECK(report.failed == 2);
    CHECK(p.Names() == Names{"Bj_rk", "Good"});
    CHECK(Read(p.Added("Good") / "song.ogg") == "audio of good");
    CHECK_FALSE(fs::exists(p.temp / "evil_rb3con"));
    CHECK_FALSE(fs::exists(p.temp / "songs" / "evil_rb3con"));

    Write(p.temp / "all.zip", StoredZip({{"../x", SongPackage(1, {{101, "Evil"}})}}));
    const Report all = p.Drop({p.temp / "all.zip"});
    REQUIRE(all.problems.size() == 1);
    CHECK(all.problems[0] == "all.zip: it has a path out of the zip, so nothing was taken from it");

    Write(p.temp / "broken.zip", "PK\x03\x04 and no more");
    CHECK(p.Drop({p.temp / "broken.zip"}).failed == 1);
}

TEST_CASE("without room nothing's copied, and it says how much is missing") {
    Player p;
    Write(p.temp / "a", SongPackage(1, {{101, "One"}}));
    WriteCloneHero(p.temp / "Song", "x");
    const uint64_t size = fs::file_size(p.temp / "a");
    p.places.free_space = [&](const fs::path&) { return std::optional<uint64_t>(kSpareBytes + size); };
    const Report report = p.Drop({p.temp / "a", p.temp / "Song"});
    CHECK(report.added == 0);
    CHECK(report.failed == 2);
    CHECK(report.missing == fs::file_size(p.temp / "Song" / "song.ini") + fs::file_size(p.temp / "Song" / "song.ogg") +
                                fs::file_size(p.temp / "Song" / "notes.chart"));
    CHECK(p.Names().empty());
    CHECK(p.Drop({p.temp / "a"}).added == 1);
}

TEST_CASE("without a content folder there's nowhere to put songs") {
    Player p;
    p.places.content_folders.clear();
    Write(p.temp / "a", SongPackage(1, {{101, "One"}}));
    const Report report = p.Drop({p.temp / "a"});
    CHECK(report.no_folder);
    CHECK(report.added == 0);
}

TEST_CASE("a big folder is asked about before anything's copied") {
    Player p;
    for (int i = 0; i < 4; i++) Write(p.temp / "big" / ("s" + std::to_string(i)), SongPackage(uint8_t(i), {{i + 1, "S"}}));
    Write(p.temp / "one", SongPackage(9, {{900, "One"}}));
    p.places.ask_songs = 4;
    CHECK(p.Drop({p.temp / "big"}).ask.empty());
    fs::remove_all(p.temp / "songs" / "added");
    p.places.ask_songs = 3;
    const Report ask = p.Drop({p.temp / "one", p.temp / "big"});
    CHECK(ask.ask == std::vector{p.temp / "big"});
    CHECK(ask.added == 0);
    CHECK(p.Names().empty());
    CHECK(p.Drop({p.temp / "one", p.temp / "big"}, Choice::kCopy).added == 5);
    // by size too
    fs::remove_all(p.temp / "songs" / "added");
    p.places.ask_songs = 50;
    p.places.ask_bytes = 1000;
    CHECK(p.Drop({p.temp / "big"}).ask.size() == 1);
    // one song is never a question, nor is a content folder
    WriteCloneHero(p.temp / "Song", std::string(2000, 'x'));
    p.places.ask_bytes = 100'000;
    CHECK(p.Drop({p.temp / "Song"}).converting == 1);
    p.places.content_folders.push_back(p.temp / "big");
    p.places.ask_songs = 1;
    CHECK(p.Drop({p.temp / "big"}).ask.empty());
}

TEST_CASE("a drive's root is known") {
#ifdef _WIN32
    CHECK(IsDriveRoot("D:\\"));
    CHECK(IsDriveRoot("\\\\server\\share"));
    CHECK(IsDriveRoot("\\\\server\\share\\"));
    CHECK_FALSE(IsDriveRoot("\\\\server\\share\\songs"));
    CHECK_FALSE(IsDriveRoot("D:\\songs"));
#else
    CHECK(IsDriveRoot("/"));
    CHECK_FALSE(IsDriveRoot("/usr/lib/"));
#endif
}

TEST_CASE("closing band3 stops a drop and leaves nothing half copied") {
    Player p;
    for (int i = 0; i < 3; i++) Write(p.temp / "from" / ("s" + std::to_string(i)), SongPackage(uint8_t(i), {{i + 1, "S"}}));
    // stopped once the first is there
    p.places.stop = [&] { return fs::exists(p.Added("s0")); };
    const Report report = p.Drop({p.temp / "from"});
    CHECK(report.stopped);
    CHECK(report.added == 1);
    CHECK(p.Names() == Names{"s0"});
}

TEST_CASE("only our own leftovers are cleaned, and not while they're being written") {
    Player p;
    Write(p.Added("a.band3-drop.part"), "half");
    Write(p.Added("Song.band3-drop.part") / "song.ini", "half");
    Write(p.Added("firefox.part"), "half");
    Write(p.Added("Mine") / "x.band3-drop.part", "not at the top");
    // scans leave them out until then
    CHECK(IsSetAside(p.Added("a.band3-drop.part")));
    {
        const DropLock lock(p.temp / "songs" / "added");
        REQUIRE(lock.held());
        CHECK_FALSE(DropLock(p.temp / "songs" / "added").held());
        CHECK(CleanLeftovers(p.temp / "songs" / "added") == 0);
    }
    CHECK(CleanLeftovers(p.temp / "songs" / "added") == 2);
    CHECK(p.Names() == Names{"Mine", "firefox.part"});
    CHECK(CleanLeftovers(p.temp / "nowhere") == 0);
}

TEST_CASE("folders past Windows' 260 characters are read") {
    Player p;
    fs::path deep = LongPath(p.temp / "deep");
    for (int i = 0; i < 8; i++) deep /= std::string(40, char('a' + i));
    fs::create_directories(deep);
    std::ofstream(deep / "pkg", std::ios::binary) << SongPackage(1, {{101, "One"}});
    const Report report = p.Drop({p.temp / "deep"});
    CHECK(report.added == 1);
    REQUIRE(report.packages.size() == 1);
    CHECK(report.packages[0] == p.Added("pkg"));
    // a long name is cut to one that opens
    const std::string name(200, 'n');
    std::ofstream(deep.parent_path() / name, std::ios::binary) << SongPackage(2, {{102, "Two"}});
    REQUIRE(p.Drop({PlainPath(deep.parent_path() / name)}).packages.size() == 1);
#ifdef _WIN32
    for (const auto& added : p.Names()) CHECK(p.Added(added).native().size() < 260);
#endif
    std::error_code ec;
    fs::remove_all(LongPath(p.temp / "deep"), ec);
}

TEST_CASE("the messages, for none, one and many") {
    Report one{.added = 1, .names = {"One"}};
    CHECK(ResultMessage(one, Conversion::kRunning).title == "Song added");
    CHECK(ResultMessage(one, Conversion::kRunning).line == "Added 1 song: One.");
    CHECK_FALSE(ResultMessage(one, Conversion::kRunning).problem);

    Report many{.added = 12, .already = 2, .names = {"One", "Two", "Three", "Four"}};
    CHECK(ResultMessage(many, Conversion::kRunning).title == "Songs added");
    CHECK(ResultMessage(many, Conversion::kRunning).line ==
          "Added 12 songs: One, Two, Three and 9 more. 2 were already in your library.");
    CHECK(ResultMessage({.added = 2, .versions = 1, .names = {"A", "B"}}, Conversion::kRunning).line ==
          "Added 2 songs: A and B. 1 is another version of a song you have, so it was left out.");

    CHECK(ResultMessage({.already = 1}, Conversion::kRunning).line == "That song is already in your library.");
    CHECK(ResultMessage({.already = 3}, Conversion::kRunning).line == "Those 3 songs are already in your library.");
    CHECK_FALSE(ResultMessage({.already = 3}, Conversion::kRunning).problem);
    CHECK(ResultMessage({.versions = 1}, Conversion::kRunning).line == "That's another version of a song you have.");

    const Report hero{.converting = 1, .names = {"Song"}};
    CHECK(ResultMessage(hero, Conversion::kRunning).line ==
          "Added 1 Clone Hero song: Song. It's being converted, and in the Music Library after that.");
    CHECK(ResultMessage(hero, Conversion::kAtStart).line ==
          "Added 1 Clone Hero song: Song. It'll be converted when the game starts.");
    CHECK(ResultMessage({.converting = 2, .names = {"A", "B"}}, Conversion::kNeedsAnswer).line ==
          "Added 2 Clone Hero songs: A and B. They need converting first: say yes to its one-time download in "
          "Settings > Content Import.");
    CHECK(ResultMessage({.added = 1, .converting = 1, .names = {"A", "B"}}, Conversion::kPaused).line ==
          "Added 2 songs: A and B. 1 Clone Hero song is among them. It waits: converting is paused in Settings > "
          "Content Import.");

    const Message some = ResultMessage({.added = 1, .names = {"A"}, .failed = 1, .problems = {"b: it can't be read"}},
                                       Conversion::kRunning);
    CHECK(some.title == "Some songs weren't added");
    CHECK(some.line == "Added 1 song: A. 1 song couldn't be added.");
    CHECK(some.detail == "b: it can't be read.");
    CHECK(some.problem);

    const Message room = ResultMessage({.failed = 2, .missing = uint64_t{3} << 29}, Conversion::kRunning);
    CHECK(room.line == "There isn't room for them: the drive with your songs folder needs 1.5 GB more free space.");

    const Message none = ResultMessage({.nothing_in = {"photo.jpg"}}, Conversion::kRunning);
    CHECK(none.title == "No songs added");
    CHECK(none.line == "No songs were found in photo.jpg.");
    CHECK(none.problem);
    CHECK(ResultMessage({.others = {{Other::kArchive, "a.rar"}}}, Conversion::kRunning).line ==
          "a.rar has to be extracted first. Then drop the songs in it here.");
    CHECK(ResultMessage({.others = {{Other::kSave, "save"}}}, Conversion::kRunning).line ==
          "save is a save. Settings > Game > Profile > Import Xbox 360 save takes it.");
    CHECK(ResultMessage({.no_folder = true}, Conversion::kRunning).line ==
          "band3 has no songs folder to put them in. Choose one in Settings > Game.");
}

TEST_CASE("the question names what was dropped") {
    CHECK(AskMessage({fs::path("x") / "Customs"}, true).line == "Customs is a big folder of songs.");
    CHECK(AskMessage({"a", "b"}, true).line == "You dropped 2 big folders of songs.");
#ifdef _WIN32
    CHECK(AskMessage({"D:\\"}, true).line == "D:\\ is a whole drive.");
#else
    CHECK(AskMessage({"/"}, true).line == "/ is a whole drive.");
#endif
}

TEST_CASE("a folder used where it is says when its songs come") {
    CHECK(UsedMessage({fs::path("Customs")}, false).line ==
          "Customs is one of your song folders now. Its songs are there when the game starts.");
    // by its name: a long path would be cut before it
    const fs::path deep = fs::temp_directory_path() / std::string(80, 'x') / "Customs";
    CHECK(UsedMessage({deep}, false).line.starts_with("Customs is one of"));
    CHECK(UsedMessage({deep / ""}, false).line.starts_with("Customs is one of"));
    CHECK(UsedMessage({deep.root_path()}, false).line.starts_with(deep.root_path().string() + " is one of"));
    CHECK(UsedMessage({"a", "b"}, true).line ==
          "2 folders are among your song folders now. Their songs are there the next time band3 starts.");
}

TEST_CASE("one gesture's files are one drop") {
    DropBatch batch;
    // hovering over the window and leaving again
    batch.Begin();
    CHECK(batch.open());
    CHECK_FALSE(batch.Complete());
    CHECK_FALSE(batch.open());

    batch.Begin();
    CHECK_FALSE(batch.File("a"));
    CHECK_FALSE(batch.File("b"));
    const auto drop = batch.Complete();
    REQUIRE(drop);
    CHECK(*drop == std::vector<fs::path>{"a", "b"});
    CHECK_FALSE(batch.Complete());

    // a file without a start is a drop of its own, and an empty path none
    CHECK(batch.File("c") == std::vector<fs::path>{"c"});
    CHECK_FALSE(batch.File(""));
}
