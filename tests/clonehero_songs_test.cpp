// Checks finding Clone Hero and YARG songs and keeping track of their
// conversions (src/Content/clonehero_songs.cpp): song-folder detection, the
// manifest's up-to-date check, orphans at startup, songs.json, the player's
// settings, and the converter's per-song protocol lines.

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "src/Content/clonehero_songs.h"
#include "src/Content/content_import.h"
#include "src/Net/json.h"

namespace fs = std::filesystem;
using namespace band3::content::clonehero;

namespace {

struct TempRoot {
    fs::path path;
    explicit TempRoot(const char* name) {
        path = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteText(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
}

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// sets the file's last write to `unix_seconds`
void SetTime(const fs::path& p, int64_t unix_seconds) {
    const std::chrono::sys_seconds sys{std::chrono::seconds(unix_seconds)};
#ifdef _LIBCPP_VERSION
    const auto file_time = std::chrono::file_clock::from_sys(sys);
#else
    const auto file_time = std::chrono::clock_cast<std::chrono::file_clock>(sys);
#endif
    fs::last_write_time(p, file_time);
}

// a song folder: song.ini (4 bytes) and a chart (5 bytes), and maybe audio
fs::path MakeSong(const fs::path& dir, std::string chart = "notes.mid", std::string ini = "song.ini") {
    WriteText(dir / ini, "[so]");
    WriteText(dir / chart, "MThd!");
    return dir;
}

const FoundSong* Find(const std::vector<FoundSong>& songs, const fs::path& source) {
    for (const auto& s : songs) {
        if (s.source == source) return &s;
    }
    return nullptr;
}

ManifestEntry Built(const FoundSong& song, std::string package) {
    ManifestEntry e;
    e.kind = song.kind;
    e.size = song.size;
    e.mtime = song.mtime;
    e.status = "built";
    e.shortname = "ch_0123456789ab";
    e.song_id = 2100000123;
    e.package = std::move(package);
    e.recipe_version = kCloneHeroRecipeVersion;
    e.name = "Song";
    e.artist = "Artist";
    return e;
}

}  // namespace

TEST_CASE("clonehero song folders need song.ini and a chart the converter takes, in any case") {
    CHECK(IsSongFolderListing({"song.ini", "notes.mid"}));
    CHECK(IsSongFolderListing({"Song.INI", "NOTES.CHART", "guitar.ogg"}));
    CHECK(IsSongFolderListing({"album.png", "notes.chart", "song.ini"}));
    // as find_chart (tools/content_import/clonehero/__init__.py; its test
    // test_chart_names_band3_finds_are_the_ones_the_converter_takes): notes.midi
    // and any other .chart too
    CHECK(IsSongFolderListing({"song.ini", "notes.midi"}));
    CHECK(IsSongFolderListing({"song.ini", "Song [Y].chart"}));
    CHECK_FALSE(IsSongFolderListing({"song.ini"}));
    CHECK_FALSE(IsSongFolderListing({"notes.mid", "notes.chart"}));
    CHECK_FALSE(IsSongFolderListing({"song.ini.bak", "notes.mid"}));
    CHECK_FALSE(IsSongFolderListing({"song.ini", "notes.txt", "notes.mid.bak"}));
    CHECK_FALSE(IsSongFolderListing({}));
}

TEST_CASE("clonehero FindSongs finds folders and .sng files, nested, and skips what a package's place skips") {
    TempRoot root("band3_clonehero_find");
    const fs::path lib = root.path / "lib";
    const fs::path a = MakeSong(lib / "Artist - A");
    WriteText(a / "song.ogg", "0123456789");  // 10 bytes
    SetTime(a / "song.ini", 1700000000);
    SetTime(a / "notes.mid", 1700000500);
    SetTime(a / "song.ogg", 1600000000);
    const fs::path b = MakeSong(lib / "B", "Notes.Chart", "SONG.INI");
    MakeSong(lib / "Pack" / "Disc 1" / "E");
    WriteText(lib / "OnlyIni" / "song.ini", "[song]");
    WriteText(lib / "OnlyChart" / "notes.chart", "[Song]");
    WriteText(lib / "x.sng", "SNGPKG--");  // 8 bytes
    SetTime(lib / "x.sng", 1650000000);
    WriteText(lib / "Pack" / "Y.SNG", "SNG");
    WriteText(lib / "z.sng.part", "half");
    WriteText(lib / "old.sng.setaside", "SNG");
    MakeSong(lib / "Hidden.setaside");
    MakeSong(lib / "Downloading.part");
    MakeSong(lib / "Hidden.setaside" / "Inner");
    // band3's own conversions, under its user data, when a content folder holds it
    const fs::path user_data = lib / "band3";
    MakeSong(Folder(user_data) / "songs" / "H");
    // a folder within a song folder is still looked in
    MakeSong(a / "Bonus");

    std::vector<std::string> problems;
    const auto songs = FindSongs({lib, lib / "Pack", root.path / "missing"}, Folder(user_data), &problems);
    REQUIRE(songs.size() == 6);
    const FoundSong* fa = Find(songs, a);
    REQUIRE(fa);
    CHECK(fa->kind == SourceKind::kFolder);
    CHECK(fa->size == 4 + 5 + 10);
    CHECK(fa->mtime == 1700000500);
    CHECK(Find(songs, b));
    CHECK(Find(songs, a / "Bonus"));
    const FoundSong* e = Find(songs, lib / "Pack" / "Disc 1" / "E");
    REQUIRE(e);  // once, though both folders reach it
    const FoundSong* x = Find(songs, lib / "x.sng");
    REQUIRE(x);
    CHECK(x->kind == SourceKind::kSng);
    CHECK(x->size == 8);
    CHECK(x->mtime == 1650000000);
    const FoundSong* y = Find(songs, lib / "Pack" / "Y.SNG");
    REQUIRE(y);
    CHECK(y->kind == SourceKind::kSng);
    CHECK_FALSE(Find(songs, lib / "OnlyIni"));
    CHECK_FALSE(Find(songs, lib / "OnlyChart"));
    CHECK_FALSE(Find(songs, lib / "Hidden.setaside"));
    CHECK_FALSE(Find(songs, lib / "Downloading.part"));
    CHECK_FALSE(Find(songs, Folder(user_data) / "songs" / "H"));
    // the results don't depend on the order the file system lists
    for (size_t i = 1; i < songs.size(); i++) CHECK(songs[i - 1].source < songs[i].source);

    // ReadSource gives what FindSongs did, and nullopt once it isn't a song
    const auto again = ReadSource(a, SourceKind::kFolder);
    REQUIRE(again);
    CHECK(again->size == fa->size);
    CHECK(again->mtime == fa->mtime);
    CHECK(ReadSource(lib / "x.sng", SourceKind::kSng)->size == 8);
    CHECK_FALSE(ReadSource(lib / "OnlyIni", SourceKind::kFolder));
    CHECK_FALSE(ReadSource(lib / "gone.sng", SourceKind::kSng));
    CHECK_FALSE(ReadSource(lib / "x.sng", SourceKind::kFolder));
}

TEST_CASE("clonehero manifest round-trips and the up-to-date check") {
    TempRoot root("band3_clonehero_manifest");
    const fs::path user_data = root.path / "ud";
    const FoundSong song{root.path / "lib" / "S\xC3\xB6ng \"1\"", SourceKind::kFolder, 1234, 1700000000};
    Manifest m;
    m.songs[SourceKey(song.source)] = Built(song, "songs/ch_0123456789ab.stfs");
    ManifestEntry failed;
    failed.kind = SourceKind::kSng;
    failed.size = 10;
    failed.mtime = 20;
    failed.status = "failed";
    failed.reason = "no notes in the chart";
    failed.recipe_version = kCloneHeroRecipeVersion;
    m.songs["C:\\lib\\bad.sng"] = failed;
    REQUIRE(WriteManifest(user_data, m).empty());
    const Manifest read = ReadManifest(user_data);
    REQUIRE(read.songs.size() == 2);
    const ManifestEntry& e = read.songs.at(SourceKey(song.source));
    CHECK(e.status == "built");
    CHECK(e.song_id == 2100000123);
    CHECK(e.shortname == "ch_0123456789ab");
    CHECK(e.name == "Song");
    CHECK(e.mtime == 1700000000);
    CHECK(read.songs.at("C:\\lib\\bad.sng").reason == "no notes in the chart");
    CHECK(read.songs.at("C:\\lib\\bad.sng").kind == SourceKind::kSng);
    CHECK(FormatManifest(read) == FormatManifest(m));

    // unreadable or another schema: none
    CHECK_FALSE(ParseManifest("{\"schema_version\":2,\"songs\":{}}"));
    CHECK_FALSE(ParseManifest("not json"));
    CHECK(ReadManifest(root.path / "nowhere").songs.empty());
    bool ok = false;
    CHECK(ReadManifest(root.path / "nowhere", &ok).songs.empty());
    CHECK(ok);  // none is a manifest read
    ReadManifest(user_data, &ok);
    CHECK(ok);
    WriteText(ManifestPath(root.path / "broken"), "{\"schema_version\":1,\"songs\":");
    CHECK(ReadManifest(root.path / "broken", &ok).songs.empty());
    CHECK_FALSE(ok);

    // built: only with its package there, or set aside by the player
    CHECK_FALSE(IsUpToDate(e, song, user_data));
    for (const char* aside : {".setaside", ".setaside-next"}) {
        const fs::path file = SongsFolder(user_data) / (std::string("ch_0123456789ab.stfs") + aside);
        WriteText(file, "CON ");
        CHECK_MESSAGE(IsUpToDate(e, song, user_data), aside);
        CHECK(PackageKept(user_data, e));
        fs::remove(file);
    }
    CHECK_FALSE(PackageKept(user_data, e));
    WriteText(SongsFolder(user_data) / "ch_0123456789ab.stfs", "CON ");
    CHECK(IsUpToDate(e, song, user_data));
    FoundSong changed = song;
    changed.size++;
    CHECK_FALSE(IsUpToDate(e, changed, user_data));
    changed = song;
    changed.mtime++;
    CHECK_FALSE(IsUpToDate(e, changed, user_data));
    changed = song;
    changed.kind = SourceKind::kSng;
    CHECK_FALSE(IsUpToDate(e, changed, user_data));
    ManifestEntry old = e;
    old.recipe_version = kCloneHeroRecipeVersion - 1;
    CHECK_FALSE(IsUpToDate(old, song, user_data));
    // failed ones aren't tried again while they match; skipped ones always are
    // (the song whose id they'd take may be gone)
    const FoundSong bad{"C:\\lib\\bad.sng", SourceKind::kSng, 10, 20};
    CHECK(IsUpToDate(failed, bad, user_data));
    CHECK_FALSE(IsUpToDate(failed, FoundSong{bad.source, bad.kind, 11, 20}, user_data));
    ManifestEntry skipped = failed;
    skipped.status = "skipped";
    CHECK_FALSE(IsUpToDate(skipped, bad, user_data));
    ManifestEntry odd = failed;
    odd.status = "building";
    CHECK_FALSE(IsUpToDate(odd, bad, user_data));
}

TEST_CASE("clonehero package paths stay in imports/clonehero/songs") {
    const fs::path ud = fs::path("ud");
    ManifestEntry e;
    e.package = "songs/ch_1.stfs";
    CHECK(PackagePath(ud, e) == SongsFolder(ud) / "ch_1.stfs");
    for (const char* bad : {"../x.stfs", "songs/../x.stfs", "songs/a/b.stfs", "songs\\..\\x", "/songs/x",
                            "other/x.stfs", "songs/", "songs/..", "songs/C:x", "C:\\songs\\x"}) {
        e.package = bad;
        CHECK_MESSAGE(PackagePath(ud, e).empty(), bad);
    }
}

TEST_CASE("clonehero songs.json is what the converter reads") {
    const std::vector<FoundSong> songs = {
        {fs::path("C:\\Songs\\A \"B\""), SourceKind::kFolder, 123, 1700000000},
        {fs::path("C:\\Songs\\x.sng"), SourceKind::kSng, 18446744073709ull, -5},
    };
    const std::string json = FormatSongsJson(songs);
    CHECK(json ==
          "{\"schema_version\":1,\"songs\":[{\"source\":\"C:\\\\Songs\\\\A \\\"B\\\"\",\"kind\":\"folder\","
          "\"size\":123,\"mtime\":1700000000},{\"source\":\"C:\\\\Songs\\\\x.sng\",\"kind\":\"sng\","
          "\"size\":18446744073709,\"mtime\":-5}]}\n");
    const auto parsed = band3::json::Parse(json);
    REQUIRE(parsed);
    CHECK((*parsed)["songs"].Items()[0]["source"].Text() == "C:\\Songs\\A \"B\"");
    CHECK(FormatSongsJson({}) == "{\"schema_version\":1,\"songs\":[]}\n");
}

TEST_CASE("clonehero PlanConversion: new, up to date, changed while listed, retried") {
    TempRoot root("band3_clonehero_plan");
    const fs::path ud = root.path / "ud";
    const FoundSong fresh{root.path / "new", SourceKind::kFolder, 1, 1};
    const FoundSong same{root.path / "same", SourceKind::kFolder, 2, 2};
    const FoundSong changed{root.path / "changed", SourceKind::kFolder, 3, 3};
    const FoundSong lost{root.path / "lost", SourceKind::kFolder, 4, 4};
    const FoundSong refailed{root.path / "refailed.sng", SourceKind::kSng, 5, 5};
    const FoundSong aside{root.path / "aside", SourceKind::kFolder, 6, 6};
    const FoundSong skipped{root.path / "skipped", SourceKind::kFolder, 7, 7};
    Manifest m;
    m.songs[SourceKey(same.source)] = Built(same, "songs/same.stfs");
    // set aside from the Duplicates view: not converted again
    m.songs[SourceKey(aside.source)] = Built(aside, "songs/aside.stfs");
    WriteText(SongsFolder(ud) / "aside.stfs.setaside", "CON ");
    ManifestEntry skip_entry = Built(skipped, "");
    skip_entry.status = "skipped";
    m.songs[SourceKey(skipped.source)] = skip_entry;
    FoundSong before = changed;
    before.mtime = 1;
    m.songs[SourceKey(changed.source)] = Built(before, "songs/changed.stfs");
    m.songs[SourceKey(lost.source)] = Built(lost, "songs/lost.stfs");  // package deleted by hand
    ManifestEntry failed;
    failed.kind = SourceKind::kSng;
    failed.size = 5;
    failed.mtime = 4;
    failed.status = "failed";
    failed.recipe_version = kCloneHeroRecipeVersion;
    m.songs[SourceKey(refailed.source)] = failed;
    WriteText(SongsFolder(ud) / "same.stfs", "CON ");
    WriteText(SongsFolder(ud) / "changed.stfs", "CON ");

    const ConversionPlan plan = PlanConversion({fresh, same, changed, lost, refailed, aside, skipped}, m, ud);
    CHECK(plan.up_to_date == 2);  // same, aside
    REQUIRE(plan.next_start.size() == 1);
    CHECK(plan.next_start[0].source == changed.source);
    REQUIRE(plan.convert.size() == 4);
    CHECK(plan.convert[0].source == fresh.source);
    CHECK(plan.convert[1].source == lost.source);
    CHECK(plan.convert[2].source == refailed.source);
    CHECK(plan.convert[3].source == skipped.source);  // looked at again every run
}

TEST_CASE("clonehero startup drops orphans and changed songs' packages, and Rebuild all") {
    TempRoot root("band3_clonehero_startup");
    const fs::path ud = root.path / "ud";
    const fs::path lib = root.path / "lib";
    const fs::path songs = SongsFolder(ud);
    const auto kept = ReadSource(MakeSong(lib / "kept"), SourceKind::kFolder).value();
    const auto changed_now = ReadSource(MakeSong(lib / "changed"), SourceKind::kFolder).value();
    FoundSong changed_before = changed_now;
    changed_before.size = 1;
    const FoundSong gone{lib / "gone", SourceKind::kFolder, 9, 9};
    const FoundSong elsewhere{root.path / "other" / "song", SourceKind::kFolder, 9, 9};
    const FoundSong offline{root.path / "share" / "song", SourceKind::kFolder, 9, 9};
    Manifest m;
    m.songs[SourceKey(kept.source)] = Built(kept, "songs/kept.stfs");
    m.songs[SourceKey(changed_now.source)] = Built(changed_before, "songs/changed.stfs");
    m.songs[SourceKey(gone.source)] = Built(gone, "songs/gone.stfs");
    m.songs[SourceKey(elsewhere.source)] = Built(elsewhere, "songs/elsewhere.stfs");
    m.songs[SourceKey(offline.source)] = Built(offline, "songs/offline.stfs");
    ManifestEntry evil = Built(gone, "../evil.stfs");
    m.songs[SourceKey(lib / "evil")] = evil;
    for (const char* name : {"kept.stfs", "changed.stfs", "gone.stfs", "elsewhere.stfs", "offline.stfs",
                             "half.stfs.part"}) {
        WriteText(songs / name, "CON ");
    }
    WriteText(Folder(ud) / "evil.stfs", "not ours to delete");
    const std::vector<fs::path> folders = {lib, root.path / "share"};  // share isn't there now

    SUBCASE("not converting this run: changed songs keep their packages") {
        const StartupPlan plan = PlanStartup(m, folders, false, false);
        CHECK(plan.orphans == 3);  // gone, elsewhere, evil
        CHECK(plan.changed == 0);
        Manifest after = m;
        size_t removed = 0;
        CHECK(ApplyStartup(ud, after, plan, &removed).empty());
        CHECK(removed == 3);  // gone.stfs, elsewhere.stfs, the .part
        CHECK(fs::exists(songs / "kept.stfs"));
        CHECK(fs::exists(songs / "changed.stfs"));
        CHECK(fs::exists(songs / "offline.stfs"));
        CHECK_FALSE(fs::exists(songs / "gone.stfs"));
        CHECK_FALSE(fs::exists(songs / "elsewhere.stfs"));
        CHECK_FALSE(fs::exists(songs / "half.stfs.part"));
        CHECK(fs::exists(Folder(ud) / "evil.stfs"));
        const Manifest written = ReadManifest(ud);
        CHECK(written.songs.size() == 3);
        CHECK(written.songs.contains(SourceKey(kept.source)));
        CHECK(written.songs.contains(SourceKey(changed_now.source)));
        CHECK(written.songs.contains(SourceKey(offline.source)));
    }
    SUBCASE("converting this run: changed songs' old packages go too") {
        const StartupPlan plan = PlanStartup(m, folders, true, false);
        CHECK(plan.orphans == 3);
        CHECK(plan.changed == 1);
        Manifest after = m;
        CHECK(ApplyStartup(ud, after, plan).empty());
        CHECK_FALSE(fs::exists(songs / "changed.stfs"));
        CHECK(fs::exists(songs / "kept.stfs"));
        CHECK(ReadManifest(ud).songs.size() == 2);
    }
    SUBCASE("Rebuild all deletes every package and entry, and nothing outside songs/") {
        const StartupPlan plan = PlanStartup(m, folders, false, true);
        CHECK(plan.rebuild_all);
        Manifest after = m;
        CHECK(ApplyStartup(ud, after, plan).empty());
        CHECK(after.songs.empty());
        CHECK(fs::is_empty(songs));
        CHECK(fs::exists(Folder(ud) / "evil.stfs"));
        CHECK(ReadManifest(ud).songs.empty());
        CHECK(fs::exists(lib / "kept" / "song.ini"));  // the songs themselves stay
    }
    SUBCASE("a gone song's set aside package goes too, and strays no entry names") {
        WriteText(songs / "gone.stfs.setaside", "CON ");
        WriteText(songs / "kept.stfs.setaside", "CON ");  // the player's choice: stays
        WriteText(songs / "stray.stfs", "CON ");         // written, never recorded
        WriteText(songs / "notes.txt", "not a package");
        StartupPlan plan = PlanStartup(m, folders, false, false);
        plan.remove_strays = true;
        Manifest after = m;
        CHECK(ApplyStartup(ud, after, plan).empty());
        CHECK_FALSE(fs::exists(songs / "gone.stfs.setaside"));
        CHECK(fs::exists(songs / "kept.stfs.setaside"));
        CHECK_FALSE(fs::exists(songs / "stray.stfs"));
        CHECK(fs::exists(songs / "notes.txt"));
        CHECK(fs::exists(songs / "kept.stfs"));
        CHECK(fs::exists(songs / "offline.stfs"));  // an entry names it
        CHECK(fs::exists(Folder(ud) / "evil.stfs"));
    }
    SUBCASE("strays stay unless asked (an unreadable manifest names none)") {
        WriteText(songs / "stray.stfs", "CON ");
        Manifest none;
        CHECK(ApplyStartup(ud, none, PlanStartup(none, folders, false, false)).empty());
        CHECK(fs::exists(songs / "stray.stfs"));
        CHECK(fs::exists(songs / "kept.stfs"));
    }
    SUBCASE("a configured folder that isn't there keeps its songs' packages") {
        // the default "songs" folder missing: passed as configured, not left out
        Manifest only;
        only.songs[SourceKey(kept.source)] = m.songs[SourceKey(kept.source)];
        fs::rename(lib, root.path / "lib moved");
        CHECK(PlanStartup(only, {lib}, true, false).drop.empty());
        CHECK(PlanStartup(only, {}, true, false).drop.size() == 1);  // why it must be passed
        fs::rename(root.path / "lib moved", lib);
    }
    SUBCASE("nothing to do writes nothing") {
        Manifest only;
        only.songs[SourceKey(kept.source)] = m.songs[SourceKey(kept.source)];
        const StartupPlan plan = PlanStartup(only, folders, true, false);
        CHECK(plan.drop.empty());
        CHECK(ApplyStartup(ud, only, plan).empty());
        CHECK_FALSE(fs::exists(ManifestPath(ud)));
    }
}

TEST_CASE("clonehero settings round-trip, and default when unreadable") {
    TempRoot root("band3_clonehero_settings");
    const Settings none = ReadSettings(root.path);
    CHECK_FALSE(none.paused);
    CHECK(none.consent == Consent::kUnasked);
    CHECK_FALSE(none.rebuild_pending);
    Settings s;
    s.paused = true;
    s.consent = Consent::kNo;
    s.rebuild_pending = true;
    REQUIRE(WriteSettings(root.path, s).empty());
    const Settings read = ReadSettings(root.path);
    CHECK(read.paused);
    CHECK(read.consent == Consent::kNo);
    CHECK(read.rebuild_pending);
    s.consent = Consent::kYes;
    CHECK(ParseSettings(FormatSettings(s))->consent == Consent::kYes);
    CHECK_FALSE(ParseSettings("[1,2]"));
}

TEST_CASE("clonehero left out songs and the built count come from the manifest") {
    TempRoot root("band3_clonehero_counts");
    Manifest m;
    const FoundSong built{root.path / "b", SourceKind::kFolder, 1, 1};
    m.songs[SourceKey(built.source)] = Built(built, "songs/b.stfs");
    m.songs[SourceKey(root.path / "nopackage")] = Built(built, "songs/missing.stfs");
    ManifestEntry skipped;
    skipped.status = "skipped";
    skipped.reason = "its song_id is another song's";
    skipped.name = "Zed";
    skipped.artist = "Band";
    m.songs[SourceKey(root.path / "z")] = skipped;
    ManifestEntry failed;
    failed.status = "failed";
    m.songs[SourceKey(root.path / "Folder Name")] = failed;
    WriteText(SongsFolder(root.path) / "b.stfs", "CON ");
    CHECK(BuiltCount(m, root.path) == 1);
    const auto left = LeftOut(m);
    REQUIRE(left.size() == 2);
    CHECK(left[0].title == "Band - Zed");
    CHECK(left[0].reason == "its song_id is another song's");
    CHECK(left[1].title == "Folder Name");
    CHECK(left[1].reason == "couldn't be converted");
}

TEST_CASE("content_import ParseRunnerLine reads the clonehero per-song stages") {
    using band3::content_import::ParseRunnerLine;
    const auto done = ParseRunnerLine(
        "@@IMPORT {\"stage\":\"song_done\",\"game\":\"clonehero\",\"item\":\"C:\\\\Songs\\\\A\","
        "\"package\":\"songs/ch_0123456789ab.stfs\",\"shortname\":\"ch_0123456789ab\",\"song_id\":2100000123,"
        "\"name\":\"T\xC3\xADtulo\",\"artist\":\"Band\"}\r\n");
    REQUIRE(done);
    CHECK(done->stage == "song_done");
    CHECK(done->game == "clonehero");
    CHECK(done->item == "C:\\Songs\\A");
    CHECK(done->package == "songs/ch_0123456789ab.stfs");
    CHECK(done->shortname == "ch_0123456789ab");
    CHECK(done->song_id == 2100000123);
    CHECK(done->name == "T\xC3\xADtulo");
    CHECK(done->artist == "Band");

    const auto failed = ParseRunnerLine(
        "@@IMPORT {\"stage\":\"song_failed\",\"game\":\"clonehero\",\"item\":\"x.sng\",\"error\":\"no chart\"}");
    REQUIRE(failed);
    CHECK(failed->stage == "song_failed");
    CHECK(failed->error == "no chart");
    CHECK(failed->package.empty());

    const auto skipped = ParseRunnerLine(
        "@@IMPORT {\"stage\":\"song_skipped\",\"game\":\"clonehero\",\"item\":\"y\","
        "\"skipped_reason\":\"its song_id is taken\"}");
    REQUIRE(skipped);
    CHECK(skipped->skipped_reason == "its song_id is taken");

    const auto progress = ParseRunnerLine(
        "@@IMPORT {\"stage\":\"progress\",\"game\":\"clonehero\",\"done\":3,\"total\":9,\"item\":\"z\"}");
    REQUIRE(progress);
    CHECK(progress->done == 3);
    CHECK(progress->total == 9);

    const auto end = ParseRunnerLine(
        "@@IMPORT {\"stage\":\"done\",\"game\":\"clonehero\",\"built\":5,\"failed\":1,\"skipped\":2}");
    REQUIRE(end);
    CHECK(end->built == 5);
    CHECK(end->failed_count == 1);
    CHECK(end->skipped_count == 2);
    CHECK(end->skipped_reason.empty());
}

TEST_CASE("clonehero recipe version is the one the Python converter is checked against") {
    // tools/content_import tests read `kCloneHeroRecipeVersion = <n>;` from the header
    CHECK(kCloneHeroRecipeVersion >= 1);
}

TEST_CASE("clonehero convert lock: one holder at a time, let go when it ends") {
    TempRoot root("band3_clonehero_lock");
    {
        const ConvertLock first(root.path);
        REQUIRE(first.held());
        const ConvertLock second(root.path);
        CHECK_FALSE(second.held());
        CHECK(fs::exists(Folder(root.path) / std::string(kLockFileName)));
    }
    const ConvertLock again(root.path);
    CHECK(again.held());
    CHECK_FALSE(ConvertLock(fs::path()).held());
}

TEST_CASE("clonehero converter jobs: half the hardware threads, from 1 to 4") {
    CHECK(ConverterJobs(0) == 1);  // unknown
    CHECK(ConverterJobs(1) == 1);
    CHECK(ConverterJobs(2) == 1);
    CHECK(ConverterJobs(6) == 3);
    CHECK(ConverterJobs(8) == 4);
    CHECK(ConverterJobs(32) == 4);
}
