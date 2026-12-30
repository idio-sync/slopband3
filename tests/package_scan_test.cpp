// Checks reading STFS package headers and finding packages in folders
// (src/Content/package_scan.cpp), with headers built here.

#include <chrono>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>
#include "src/Content/header_cache.h"
#include "src/Content/package_scan.h"

namespace fs = std::filesystem;
using namespace band3::content;

namespace {

void PutU32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    b[at] = uint8_t(v >> 24); b[at + 1] = uint8_t(v >> 16); b[at + 2] = uint8_t(v >> 8); b[at + 3] = uint8_t(v);
}

std::vector<uint8_t> MakeHeader(const char* magic, uint32_t type, uint32_t title, uint8_t id_byte,
                                const std::u16string& name) {
    std::vector<uint8_t> b(0x1000, 0);
    for (int i = 0; i < 4; i++) b[i] = uint8_t(magic[i]);
    for (int i = 0; i < 20; i++) b[0x32C + i] = uint8_t(id_byte + i);
    PutU32(b, 0x344, type);
    PutU32(b, 0x360, title);
    for (size_t i = 0; i < name.size(); i++) {
        b[0x411 + i * 2] = uint8_t(name[i] >> 8);
        b[0x411 + i * 2 + 1] = uint8_t(name[i]);
    }
    return b;
}

void Write(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                std::streamsize(bytes.size()));
}

}

TEST_CASE("a custom song's header reads back") {
    auto b = MakeHeader("CON ", 1, kRb3TitleId, 0xA0, u"Accept - Balls to The Wall");
    // licence 0: all bits, flags set; licence 1: bits but no flags, ignored
    PutU32(b, 0x22C + 8, 0xFFFFFFFF); PutU32(b, 0x22C + 12, 1);
    PutU32(b, 0x23C + 8, 0x0000F000); PutU32(b, 0x23C + 12, 0);
    auto h = ParsePackageHeader(b);
    REQUIRE(h);
    CHECK(h->magic == 0x434F4E20);
    CHECK(h->content_type == 1);
    CHECK(h->title_id == kRb3TitleId);
    CHECK(h->license_mask == 0xFFFFFFFF);
    CHECK(h->content_id == "A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3");
    CHECK(h->display_name == u"Accept - Balls to The Wall");
}

TEST_CASE("LIVE and PIRS are packages; anything else isn't") {
    CHECK(ParsePackageHeader(MakeHeader("LIVE", 2, kRb3TitleId, 1, u"x")));
    CHECK(ParsePackageHeader(MakeHeader("PIRS", 2, kRb3TitleId, 1, u"x")));
    CHECK_FALSE(ParsePackageHeader(MakeHeader("RIFF", 2, kRb3TitleId, 1, u"x")));
    auto short_file = MakeHeader("CON ", 1, kRb3TitleId, 1, u"x");
    short_file.resize(kHeaderBytes - 1);
    CHECK_FALSE(ParsePackageHeader(short_file));
}

TEST_CASE("a display name filling all 128 characters has no terminator") {
    auto h = ParsePackageHeader(MakeHeader("CON ", 1, kRb3TitleId, 1, std::u16string(128, u'a')));
    REQUIRE(h);
    CHECK(h->display_name.size() == 128);
}

TEST_CASE("scanning keeps one of each RB3 package and skips the rest") {
    const fs::path root = fs::temp_directory_path() / "band3_scan_test";
    fs::remove_all(root);
    const auto song = MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Song");
    Write(root / "a" / "Song_rb3con", song);
    Write(root / "a" / "sub" / "Song copy", song);              // same content ID: once
    Write(root / "a" / "Other", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Other"));
    Write(root / "a" / "rb2_song", MakeHeader("CON ", 2, 0x45410869, 0x70, u"RB2"));  // RB3 reads RB2's
    Write(root / "a" / "forza", MakeHeader("CON ", 2, 0x4D5307E6, 0x90, u"Car"));      // another game's
    Write(root / "a" / "notes.txt", std::vector<uint8_t>(10, 'x'));                    // junk
    Write(root / "a" / "Coming_1.part", MakeHeader("CON ", 1, kRb3TitleId, 0xB0, u"Coming"));  // downloading
    std::vector<std::string> problems;
    auto found = ScanFolders({root / "a", root / "missing"}, kRb3TitleIds, &problems);
    REQUIRE(found.size() == 3);
    std::set<std::u16string> names;
    for (const auto& package : found) names.insert(package.header.display_name);
    CHECK(names == std::set<std::u16string>{u"Song", u"Other", u"RB2"});
    // the missing folder is reported by name; junk and the other title aren't problems
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].find("missing") != std::string::npos);
    fs::remove_all(root);
}

TEST_CASE("the first folder listed wins a content ID found in two") {
    const fs::path root = fs::temp_directory_path() / "band3_scan_order_test";
    fs::remove_all(root);
    Write(root / "first" / "song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"First"));
    Write(root / "second" / "song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Second"));
    Write(root / "second" / "other", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Other"));
    std::vector<DroppedPackage> dropped;
    auto found = ScanFolders({root / "first", root / "second"}, kRb3TitleIds, nullptr, &dropped);
    REQUIRE(found.size() == 2);
    CHECK(found[0].header.display_name == u"First");
    CHECK(found[1].header.display_name == u"Other");
    // the copy left out, and the file listed in its place
    REQUIRE(dropped.size() == 1);
    CHECK(dropped[0].path == root / "second" / "song");
    CHECK(dropped[0].kept == root / "first" / "song");

    // folders that overlap meet the same file twice: it's no copy
    dropped.clear();
    found = ScanFolders({root, root / "first"}, kRb3TitleIds, nullptr, &dropped);
    REQUIRE(dropped.size() == 1);
    CHECK(dropped[0].path == root / "second" / "song");
    fs::remove_all(root);
}

TEST_CASE("a folder's files are listed with its subfolders', and one that isn't there is a problem") {
    const fs::path root = fs::temp_directory_path() / "band3_list_files_test";
    fs::remove_all(root);
    Write(root / "one", {1, 2, 3});
    Write(root / "a" / "b" / "two", {1});
    fs::create_directories(root / "empty");
    std::vector<std::string> problems;
    std::set<fs::path> paths;
    for (const auto& file : ListFiles(root, problems)) paths.insert(file.path());
    CHECK(paths == std::set<fs::path>{root / "one", root / "a" / "b" / "two"});
    CHECK(problems.empty());
    CHECK(ListFiles(root / "gone", problems).empty());
    CHECK(problems.size() == 1);
    fs::remove_all(root);
}

#ifdef _WIN32
TEST_CASE("a subfolder that can't be listed is a problem, and the rest of its folder is still read") {
    // a path past MAX_PATH can be made through \\?\ but not listed without it
    const fs::path root = fs::temp_directory_path() / "band3_scan_long_test";
    const fs::path long_root = L"\\\\?\\" + root.wstring();
    fs::remove_all(long_root);
    fs::create_directories(long_root / "a" / "0deep" / std::wstring(240, L'x'));
    Write(root / "a" / "z_song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"After"));
    std::vector<std::string> problems;
    auto found = ScanFolders({root / "a"}, kRb3TitleIds, &problems);
    REQUIRE(found.size() == 1);
    CHECK(found[0].header.display_name == u"After");
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].find("0deep") != std::string::npos);
    problems.clear();
    CHECK(ListFiles(root / "a", problems).size() == 1);
    CHECK(problems.size() == 1);
    fs::remove_all(long_root);
}
#endif

TEST_CASE("every file of a big tree of folders is listed once") {
    const fs::path root = fs::temp_directory_path() / "band3_list_many_test";
    fs::remove_all(root);
    std::set<fs::path> made;
    for (int i = 0; i < 40; i++) {
        const fs::path folder = root / std::to_string(i % 7) / std::to_string(i) / "deep";
        for (const fs::path& file : {folder / "one", folder.parent_path() / "two"}) {
            Write(file, {1});
            made.insert(file);
        }
    }
    std::vector<std::string> problems;
    const auto files = ListFiles(root, problems);
    std::set<fs::path> paths;
    for (const auto& file : files) paths.insert(file.path());
    CHECK(files.size() == made.size());
    CHECK(paths == made);
    CHECK(problems.empty());
    fs::remove_all(root);
}

TEST_CASE("a scan with a cache opens only new and changed files") {
    const fs::path root = fs::temp_directory_path() / "band3_header_cache_test";
    fs::remove_all(root);
    const fs::path songs = root / "songs", saved = root / "headers.bin";
    const std::vector<uint8_t> audio(kHeaderBytes * 2, 'x');
    Write(songs / "a" / "Song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"S\u00f8ng"));
    Write(songs / "b" / fs::path(u8"\u00c9t\u00e9"), MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Other"));
    Write(songs / "forza", MakeHeader("CON ", 2, 0x4D5307E6, 0x90, u"Car"));
    Write(songs / "song.ogg", audio);
    Write(songs / "song.ini", {1, 2, 3});  // too short to be a package: never opened
    // the names found, and how many files were opened, starting from what's saved
    size_t opened = 0;
    auto scan = [&](const std::vector<fs::path>& folders) {
        HeaderCache cache;
        cache.Load(saved);
        std::vector<std::string> problems;
        std::set<std::u16string> names;
        for (const auto& package : ScanFolders(folders, kRb3TitleIds, &problems, nullptr, &cache)) {
            CHECK(package.header.magic == 0x434F4E20);
            CHECK(package.header.content_id.size() == 40);
            names.insert(package.header.display_name);
        }
        opened = cache.added();
        CHECK(cache.Save(saved, !problems.empty()).empty());
        return names;
    };
    using Names = std::set<std::u16string>;
    CHECK(scan({songs}) == Names{u"S\u00f8ng", u"Other"});
    CHECK(opened == 4);
    // nothing changed: nothing opened, and the file isn't written again
    const auto written = fs::last_write_time(saved);
    CHECK(scan({songs}) == Names{u"S\u00f8ng", u"Other"});
    CHECK(opened == 0);
    CHECK(fs::last_write_time(saved) == written);

    // another time or another size is another file
    const auto time = fs::last_write_time(songs / "a" / "Song");
    Write(songs / "a" / "Song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Newer"));
    fs::last_write_time(songs / "a" / "Song", time + std::chrono::seconds(5));
    CHECK(scan({songs}) == Names{u"Newer", u"Other"});
    CHECK(opened == 1);
    auto longer = MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Longer");
    longer.push_back(0);
    Write(songs / "a" / "Song", longer);
    fs::last_write_time(songs / "a" / "Song", time + std::chrono::seconds(5));
    CHECK(scan({songs}) == Names{u"Longer", u"Other"});
    CHECK(opened == 1);

    // a folder out of reach: its files are still known once it's back
    fs::rename(songs / "b", root / "away");
    CHECK(scan({songs / "a", songs / "b"}) == Names{u"Longer"});
    fs::rename(root / "away", songs / "b");
    CHECK(scan({songs}) == Names{u"Longer", u"Other"});
    CHECK(opened == 0);

    // a file that's gone is dropped, not listed from the cache
    fs::remove(songs / "a" / "Song");
    CHECK(scan({songs}) == Names{u"Other"});
    HeaderCache cache;
    REQUIRE(cache.Load(saved));
    CHECK(!cache.Find(songs / "a" / "Song", {longer.size(), 0}));

    // an update put in place is read, whatever its size and time
    Write(songs / "b" / "New", MakeHeader("CON ", 1, kRb3TitleId, 0x70, u"Old"));
    fs::last_write_time(songs / "b" / "New", time);
    CHECK(scan({songs}) == Names{u"Old", u"Other"});
    Write(songs / "b" / "New.pending", MakeHeader("CON ", 1, kRb3TitleId, 0x70, u"New"));
    fs::last_write_time(songs / "b" / "New.pending", time);
    CHECK(scan({songs}) == Names{u"New", u"Other"});
    CHECK(scan({songs}) == Names{u"New", u"Other"});
    fs::remove_all(root);
}

TEST_CASE("a damaged header cache is ignored") {
    const fs::path root = fs::temp_directory_path() / "band3_header_cache_bad_test";
    fs::remove_all(root);
    const fs::path saved = root / "headers.bin";
    fs::create_directories(root);
    HeaderCache cache;
    CHECK(!cache.Load(saved));
    const auto header = ParsePackageHeader(MakeHeader("LIVE", 2, kRb3TitleId, 0x10, u"Song"));
    cache.Add("a/Song", {5000, -7}, header);
    cache.Add("a/junk", {6000, 8}, std::nullopt);
    CHECK(cache.Save(saved, false).empty());
    REQUIRE(cache.Load(saved));
    const auto song = cache.Find("a/Song", {5000, -7});
    REQUIRE(song);
    REQUIRE(song->header);
    CHECK(song->header->display_name == u"Song");
    CHECK(song->header->content_id == header->content_id);
    CHECK(song->header->content_type == 2);
    CHECK(!cache.Find("a/Song", {5000, -8}));
    const auto junk = cache.Find("a/junk", {6000, 8});
    REQUIRE(junk);
    CHECK(!junk->header);

    std::vector<uint8_t> bytes(fs::file_size(saved));
    std::ifstream(saved, std::ios::binary).read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    for (const size_t cut : {size_t{0}, size_t{4}, size_t{12}, bytes.size() / 2, bytes.size() - 1}) {
        Write(saved, {bytes.begin(), bytes.begin() + std::ptrdiff_t(cut)});
        CHECK(!cache.Load(saved));
    }
    for (size_t at = 0; at < bytes.size(); at++) {
        auto bad = bytes;
        bad[at] ^= 0x10;
        Write(saved, bad);
        CHECK(!cache.Load(saved));
    }
    CHECK(!cache.Find("a/Song", {5000, -7}));
    fs::remove_all(root);
}

TEST_CASE("one file reads as a package when it's an RB3 one, whole") {
    const fs::path root = fs::temp_directory_path() / "band3_read_package_test";
    fs::remove_all(root);
    Write(root / "Song", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Song"));
    Write(root / "Song_x.part", MakeHeader("CON ", 1, kRb3TitleId, 0x20, u"Coming"));
    Write(root / "forza", MakeHeader("CON ", 2, 0x4D5307E6, 0x90, u"Car"));
    Write(root / "short", std::vector<uint8_t>(16, 'x'));
    const auto song = ReadPackage(root / "Song", kRb3TitleIds);
    REQUIRE(song);
    CHECK(song->path == root / "Song");
    CHECK(song->header.display_name == u"Song");
    CHECK(!ReadPackage(root / "Song_x.part", kRb3TitleIds));  // still downloading
    CHECK(!ReadPackage(root / "forza", kRb3TitleIds));        // another game's
    CHECK(!ReadPackage(root / "short", kRb3TitleIds));
    CHECK(!ReadPackage(root / "missing", kRb3TitleIds));
    fs::remove_all(root);
}

TEST_CASE("a scan puts pending updates in place and keeps what they replace") {
    const fs::path root = fs::temp_directory_path() / "band3_update_test";
    fs::remove_all(root);
    Write(root / "Song_1", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Old"));
    Write(root / "Song_1.pending", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"New"));
    Write(root / "Other_2.replaced", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Replaced before"));
    // an update for a file that's gone: it's the file now
    Write(root / "Gone_3.pending", MakeHeader("CON ", 1, kRb3TitleId, 0x70, u"Gone"));
    std::vector<std::string> problems;
    const auto found = ScanFolders({root}, kRb3TitleIds, &problems);
    CHECK(problems.empty());
    std::set<std::u16string> names;
    for (const auto& package : found) names.insert(package.header.display_name);
    CHECK(names == std::set<std::u16string>{u"New", u"Gone"});
    CHECK(fs::exists(root / "Song_1.replaced"));
    CHECK(!fs::exists(root / "Song_1.pending"));
    CHECK(fs::exists(root / "Gone_3"));

    // a second update keeps both older versions
    Write(root / "Song_1.pending", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Newer"));
    ScanFolders({root}, kRb3TitleIds, nullptr);
    CHECK(fs::exists(root / "Song_1.replaced"));
    CHECK(fs::exists(root / "Song_1.2.replaced"));
    CHECK(ReadPackage(root / "Song_1", kRb3TitleIds)->header.display_name == u"Newer");
    fs::remove_all(root);
}

TEST_CASE("a package asked to be set aside is renamed at the next scan, and can be put back") {
    const fs::path root = fs::temp_directory_path() / "band3_set_aside_test";
    fs::remove_all(root);
    Write(root / "Keep_1", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Keep"));
    Write(root / "sub" / "Dupe_2", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Dupe"));
    CHECK(RequestSetAside(root / "sub" / "Dupe_2").empty());
    CHECK(!RequestSetAside(root / "Missing_3").empty());
    // asked for: still read until the next scan
    CHECK(fs::exists(root / "sub" / "Dupe_2"));
    auto listed = FindSetAside({root});
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].file == root / "sub" / "Dupe_2");
    CHECK(listed[0].next_launch);

    // taken back before the scan: nothing happens
    CHECK(PutBack(listed[0]).empty());
    CHECK(FindSetAside({root}).empty());
    CHECK(RequestSetAside(root / "sub" / "Dupe_2").empty());

    std::vector<std::string> problems;
    auto found = ScanFolders({root}, kRb3TitleIds, &problems);
    CHECK(problems.empty());
    REQUIRE(found.size() == 1);
    CHECK(found[0].header.display_name == u"Keep");
    CHECK(fs::exists(root / "sub" / "Dupe_2.setaside"));
    CHECK(!fs::exists(root / "sub" / "Dupe_2"));
    CHECK(!fs::exists(root / "sub" / "Dupe_2.setaside-next"));
    listed = FindSetAside({root, root / "sub"});  // overlapping folders list it once
    REQUIRE(listed.size() == 1);
    CHECK(!listed[0].next_launch);

    // the same name set aside twice isn't: the first goes back or away first
    Write(root / "sub" / "Dupe_2", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Dupe again"));
    CHECK(!RequestSetAside(root / "sub" / "Dupe_2").empty());
    CHECK(!PutBack(listed[0]).empty());  // a file by its name is there again
    fs::remove(root / "sub" / "Dupe_2");

    CHECK(PutBack(listed[0]).empty());
    CHECK(fs::exists(root / "sub" / "Dupe_2"));
    CHECK(FindSetAside({root}).empty());
    CHECK(ScanFolders({root}, kRb3TitleIds, nullptr).size() == 2);
    fs::remove_all(root);
}

TEST_CASE("a request for a package that's gone is dropped, saying so") {
    const fs::path root = fs::temp_directory_path() / "band3_set_aside_gone_test";
    fs::remove_all(root);
    Write(root / "Gone_1", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Gone"));
    CHECK(RequestSetAside(root / "Gone_1").empty());
    fs::remove(root / "Gone_1");
    std::vector<std::string> problems;
    ScanFolders({root}, kRb3TitleIds, &problems);
    CHECK(problems.size() == 1);
    CHECK(!fs::exists(root / "Gone_1.setaside-next"));
    fs::remove_all(root);
}

TEST_CASE("files waiting or replaced are set aside") {
    CHECK(IsSetAside("a/Song_1.part"));
    CHECK(IsSetAside("a/Song_1.pending"));
    CHECK(IsSetAside("a/Song_1.2.replaced"));
    CHECK(IsSetAside("a/Song_1.setaside"));
    CHECK(IsSetAside("a/Song_1.setaside-next"));
    CHECK(!IsSetAside("a/Song_1"));
    CHECK(!IsSetAside("a/DVNeverGonnaStopFinal_595481a7cbc158.68319817"));
}

TEST_CASE("folders that overlap put an update in place once") {
    const fs::path root = fs::temp_directory_path() / "band3_update_overlap_test";
    fs::remove_all(root);
    Write(root / "rv" / "Song_1", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Old"));
    Write(root / "rv" / "Song_1.pending", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"New"));
    std::vector<std::string> problems;
    const auto found = ScanFolders({root, root / "rv"}, kRb3TitleIds, &problems);
    CHECK(problems.empty());
    REQUIRE(found.size() == 1);
    CHECK(found[0].header.display_name == u"New");
    CHECK(fs::exists(root / "rv" / "Song_1.replaced"));
    CHECK(!fs::exists(root / "rv" / "Song_1.2.replaced"));
    fs::remove_all(root);
}

TEST_CASE("folders that overlap set a package aside once, and neither lists it") {
    const fs::path root = fs::temp_directory_path() / "band3_set_aside_overlap_test";
    fs::remove_all(root);
    Write(root / "rv" / "Keep_1", MakeHeader("CON ", 1, kRb3TitleId, 0x10, u"Keep"));
    Write(root / "rv" / "Dupe_2", MakeHeader("CON ", 1, kRb3TitleId, 0x40, u"Dupe"));
    CHECK(RequestSetAside(root / "rv" / "Dupe_2").empty());
    std::vector<std::string> problems;
    const auto found = ScanFolders({root, root / "rv"}, kRb3TitleIds, &problems);
    CHECK(problems.empty());
    REQUIRE(found.size() == 1);
    CHECK(found[0].header.display_name == u"Keep");
    CHECK(fs::exists(root / "rv" / "Dupe_2.setaside"));
    CHECK(!fs::exists(root / "rv" / "Dupe_2.setaside-next"));
    fs::remove_all(root);
}
