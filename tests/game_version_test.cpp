// Checks the versions of the game over the player's copy
// (src/Content/game_version.h) and adding them (src/Content/version_install.h),
// with little made-up versions.

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "disc_builder.h"
#include "game_files_builder.h"
#include "src/Content/game_version.h"
#include "src/Content/version_install.h"
#include "test_zip.h"
#include "update_builder.h"

using namespace band3::content;
using game_test::Deluxe;
using game_test::Disc;
using game_test::Files;
using game_test::Tu5;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    explicit TempFolder(const char* name) : path(fs::temp_directory_path() / "band3_game_version_test" / name) {
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void Write(const fs::path& folder, const Files& files) {
    for (const auto& [name, data] : files) disc_test::WriteFile(folder / name, data);
}

std::string ReadHost(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::string Text(const std::shared_ptr<const GameSource>& files, std::string_view path) {
    const auto bytes = files->ReadAll(path);
    return bytes ? std::string(bytes->begin(), bytes->end()) : "(none)";
}

// a zip of `files`, all inside `folder` ("RB3DX/") when given
std::string Zip(const Files& files, const std::string& folder = "") {
    std::vector<test_zip::File> entries;
    if (!folder.empty()) entries.push_back({.name = folder, .data = ""});
    entries.push_back({.name = folder + "gen/", .data = ""});
    for (const auto& [name, data] : files) entries.push_back({.name = folder + name, .data = data});
    entries.push_back({.name = "Please read before installing.txt", .data = "hello"});
    return test_zip::StoredZip(entries);
}

// inspects and adds; the error
std::string Add(const fs::path& picked, const fs::path& versions) {
    const VersionCandidate found = InspectVersion(picked);
    if (!found.error.empty()) return found.error;
    return InstallVersion(found, versions, "2026-12-29");
}

std::vector<std::string> Names(const fs::path& folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(folder, ec)) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    return names;
}
using Listed = std::vector<std::string>;

}  // namespace

TEST_CASE("game version: the setting's values") {
    CHECK(VersionChoiceFrom("auto") == VersionChoice::kAuto);
    CHECK(VersionChoiceFrom("copy") == VersionChoice::kCopy);
    CHECK(VersionChoiceFrom(VersionKey(GameVersion::kTu5)) == VersionChoice::kTu5);
    CHECK(VersionChoiceFrom(VersionKey(GameVersion::kDeluxe)) == VersionChoice::kDeluxe);
    CHECK(VersionChoiceFrom("") == VersionChoice::kAuto);
    CHECK(VersionChoiceFrom("something") == VersionChoice::kAuto);
}

TEST_CASE("game version: Title Update 5 and Deluxe are told apart by what's in the patch") {
    TempFolder folder("kinds");
    Write(folder.path / "tu5", Tu5());
    Write(folder.path / "deluxe", Deluxe());
    Write(folder.path / "disc", Disc());
    CHECK(VersionOf(FolderSource(folder.path / "tu5")) == GameVersion::kTu5);
    CHECK(VersionOf(FolderSource(folder.path / "deluxe")) == GameVersion::kDeluxe);
    CHECK_FALSE(VersionOf(FolderSource(folder.path / "disc")));
    CHECK_FALSE(VersionOf(FolderSource(folder.path / "none")));
    CHECK(DeluxeVersionIn(FolderSource(folder.path / "deluxe")) == "r1799");
    CHECK_FALSE(DeluxeVersionIn(FolderSource(folder.path / "tu5")));
}

TEST_CASE("game version: auto uses the copy's own files when they run, else Title Update 5, else Deluxe") {
    TempFolder folder("auto");
    const fs::path versions = folder.path / "game_versions", disc = folder.path / "disc.iso";
    disc_test::WriteFile(disc, disc_test::Volume(Disc()).bytes());
    const VersionSettings settings{versions, VersionChoice::kAuto};

    // nothing added: the copy as it is, for the check to say what's missing
    Game game = OpenGame(disc, settings);
    CHECK_FALSE(game.added);
    CHECK_FALSE(game.missing);
    CHECK(Text(game.files, "gen/main_xbox_0.ark") == "disc data");

    Write(versions / "deluxe", Deluxe());
    game = OpenGame(disc, settings);
    REQUIRE(game.added);
    CHECK(game.added->version == GameVersion::kDeluxe);
    CHECK(VersionOf(game.files) == GameVersion::kDeluxe);

    Write(versions / "tu5", Tu5());
    game = OpenGame(disc, settings);
    REQUIRE(game.added);
    CHECK(game.added->version == GameVersion::kTu5);
    CHECK(game.added->folder == versions / "tu5");
    CHECK(Text(game.files, "gen/patch_xbox_0.ark") == "title update");
    CHECK(Text(game.files, "gen/main_xbox_0.ark") == "disc data");
    CHECK(game.files->List("gen").size() == 4);
    CHECK_FALSE(game.PlainFolder());

    // a copy that runs already is left as it is
    Files own = Disc();
    for (const auto& [name, data] : Deluxe()) own[name] = data;
    Write(folder.path / "own", own);
    game = OpenGame(folder.path / "own", settings);
    CHECK_FALSE(game.added);
    CHECK(game.PlainFolder());
    CHECK(VersionOf(game.files) == GameVersion::kDeluxe);

    // so is another game, and a folder with no game
    disc_test::WriteFile(folder.path / "other" / "default.xex", game_test::XexHeader(0x4D5307E6, 1, 1));
    CHECK_FALSE(OpenGame(folder.path / "other", settings).added);
    fs::create_directories(folder.path / "empty");
    CHECK_FALSE(OpenGame(folder.path / "empty", settings).added);
    CHECK_FALSE(OpenGame(folder.path / "nowhere", settings).added);
    CHECK(OpenGame(folder.path / "nowhere", settings).files);
}

TEST_CASE("game version: a chosen version goes over any copy, and is never swapped for another") {
    TempFolder folder("chosen");
    const fs::path versions = folder.path / "game_versions", copy = folder.path / "copy";
    Files own = Disc();
    for (const auto& [name, data] : Deluxe()) own[name] = data;
    Write(copy, own);
    Write(versions / "tu5", Tu5());

    Game game = OpenGame(copy, {versions, VersionChoice::kTu5});
    REQUIRE(game.added);
    CHECK(VersionOf(game.files) == GameVersion::kTu5);
    CHECK_FALSE(game.missing);
    // the copy itself isn't touched, and can still be asked for
    CHECK(VersionOf(OpenGame(copy, {versions, VersionChoice::kCopy}).files) == GameVersion::kDeluxe);

    game = OpenGame(copy, {versions, VersionChoice::kDeluxe});
    CHECK_FALSE(game.added);
    CHECK(game.missing == GameVersion::kDeluxe);
    CHECK_FALSE(game.missing_why.empty());

    // one that's lost a part
    disc_test::WriteFile(versions / "tu5" / "gen" / "patch_xbox_0.ark", "tit");
    game = OpenGame(copy, {versions, VersionChoice::kTu5});
    CHECK(game.missing == GameVersion::kTu5);
    CHECK(game.missing_why.find("patch_xbox_0.ark (cut short)") != std::string::npos);
    const auto added = FindAdded(versions, GameVersion::kTu5);
    REQUIRE(added);
    CHECK(added->problem == game.missing_why);
}

TEST_CASE("game version: what OpenGame goes by, and the number that says it changed") {
    TempFolder folder("settings");
    const fs::path versions = folder.path / "game_versions";
    Write(folder.path / "disc", Disc());
    Write(versions / "tu5", Tu5());
    const VersionSettings before = CurrentVersionSettings();
    SetVersionSettings({versions, VersionChoice::kAuto});
    const uint64_t first = VersionRevision();
    CHECK(OpenGame(folder.path / "disc").added);
    CHECK(GameDataFiles(folder.path / "disc"));
    SetVersionSettings({versions, VersionChoice::kAuto});
    CHECK(VersionRevision() == first);
    SetVersionSettings({versions, VersionChoice::kCopy});
    const uint64_t second = VersionRevision();
    CHECK(second != first);
    CHECK_FALSE(OpenGame(folder.path / "disc").added);
    // a plain folder is the SDK's to mount
    CHECK_FALSE(GameDataFiles(folder.path / "disc"));
    NoteVersionsChanged();
    CHECK(VersionRevision() != second);
    SetVersionSettings(before);
}

TEST_CASE("adding a version: from a zip, a folder, one folder down, or its default.xex") {
    TempFolder folder("add");
    Write(folder.path / "plain", Tu5());
    Write(folder.path / "nested" / "RB3 TU5", Tu5());
    disc_test::WriteFile(folder.path / "tu5.zip", Zip(Tu5()));
    disc_test::WriteFile(folder.path / "nested.ZIP", Zip(Tu5(), "RB3 TU5/"));
    int n = 0;
    for (const fs::path& picked :
         {folder.path / "plain", folder.path / "plain" / "default.xex", folder.path / "nested",
          folder.path / "tu5.zip", folder.path / "nested.ZIP"}) {
        CAPTURE(picked.string());
        const VersionCandidate found = InspectVersion(picked);
        REQUIRE_MESSAGE(found.error.empty(), found.error);
        CHECK(found.version == GameVersion::kTu5);
        CHECK(found.known_xex);
        CHECK(found.files.size() == 3);
        const fs::path versions = folder.path / ("versions" + std::to_string(n++));
        uint64_t last = 0, total = 0;
        const std::string error =
            InstallVersion(found, versions, "2026-12-29", [&](uint64_t done, uint64_t all) {
                CHECK(done >= last);
                last = done;
                total = all;
                return true;
            });
        REQUIRE_MESSAGE(error.empty(), error);
        CHECK(last == total);
        CHECK(total == found.size);
        for (const auto& [name, data] : Tu5()) CHECK((ReadHost(versions / "tu5" / name) == data));
        CHECK(Names(versions) == Listed{"tu5"});
        CHECK(Names(versions / "tu5") == Listed{"default.xex", "gen", "version.toml"});
        const VersionNote note = ReadVersionNote(versions / "tu5");
        CHECK(note.date == "2026-12-29");
        CHECK(note.build.empty());
        const auto added = FindAdded(versions, GameVersion::kTu5);
        REQUIRE(added);
        CHECK(added->problem.empty());
    }
    // what it came from by name alone: no folders of the player's
    CHECK(ReadVersionNote(folder.path / "versions3" / "tu5").from == "tu5.zip");
}

TEST_CASE("adding a version: Deluxe is seen for what it is, with its build, and an unknown one is flagged") {
    TempFolder folder("deluxe");
    disc_test::WriteFile(folder.path / "RB3DX-Xbox.zip", Zip(Deluxe()));
    const VersionCandidate found = InspectVersion(folder.path / "RB3DX-Xbox.zip");
    REQUIRE_MESSAGE(found.error.empty(), found.error);
    CHECK(found.version == GameVersion::kDeluxe);
    // the made-up one isn't the one band3 is built from
    CHECK_FALSE(found.known_xex);
    CHECK(IsKnownDeluxeXex(0x979A8FDF));
    CHECK_FALSE(IsKnownDeluxeXex(0));
    const fs::path versions = folder.path / "versions";
    REQUIRE(InstallVersion(found, versions, "2026-12-29").empty());
    CHECK(ReadVersionNote(versions / "deluxe").build == "r1799");
    CHECK_FALSE(FindAdded(versions, GameVersion::kTu5));
}

TEST_CASE("adding a version: what can't be added says why, and changes nothing") {
    TempFolder folder("refused");
    const fs::path versions = folder.path / "versions";
    REQUIRE(Add([&] {
        Write(folder.path / "good", Tu5());
        return folder.path / "good";
    }(), versions).empty());

    const auto refused = [&](const fs::path& picked, std::initializer_list<const char*> says) {
        CAPTURE(picked.string());
        const std::string error = InspectVersion(picked).error;
        CAPTURE(error);
        CHECK_FALSE(error.empty());
        for (const char* word : says) {
            CAPTURE(word);
            CHECK(error.find(word) != std::string::npos);
        }
    };
    // the lone xex: the two files it lacks are named
    disc_test::WriteFile(folder.path / "lone" / "default.xex", Tu5()["default.xex"]);
    refused(folder.path / "lone", {"patch_xbox.hdr", "patch_xbox_0.ark"});
    refused(folder.path / "lone" / "default.xex", {"patch_xbox.hdr"});
    disc_test::WriteFile(folder.path / "lone.zip", Zip({{"default.xex", Tu5()["default.xex"]}}));
    refused(folder.path / "lone.zip", {"patch_xbox.hdr"});
    // the disc's own, and another game's
    Files files = Tu5();
    files["default.xex"] = Disc()["default.xex"];
    Write(folder.path / "disc", files);
    refused(folder.path / "disc", {"original disc version"});
    files["default.xex"] = game_test::XexHeader(0x45410869, 1, 1);
    disc_test::WriteFile(folder.path / "other.zip", Zip(files));
    refused(folder.path / "other.zip", {"isn't Rock Band 3's"});
    // a part gone, one cut short, and a header that isn't one
    files = Tu5();
    files.erase("gen/patch_xbox_0.ark");
    Write(folder.path / "part", files);
    refused(folder.path / "part", {"patch_xbox_0.ark"});
    files["gen/patch_xbox_0.ark"] = "x";
    disc_test::WriteFile(folder.path / "short.zip", Zip(files));
    refused(folder.path / "short.zip", {"patch_xbox_0.ark", "cut short"});
    files["gen/patch_xbox.hdr"] = "not a header";
    Write(folder.path / "header", files);
    refused(folder.path / "header", {"patch_xbox.hdr"});
    // nothing of the kind, and what band3 can't open
    fs::create_directories(folder.path / "empty");
    refused(folder.path / "empty", {"default.xex"});
    refused(folder.path / "nowhere", {});
    refused({}, {});
    disc_test::WriteFile(folder.path / "deluxe.7z", "7z");
    refused(folder.path / "deluxe.7z", {".zip"});
    disc_test::WriteFile(folder.path / "broken.zip", "PK, but no more than that of a zip");
    refused(folder.path / "broken.zip", {"zip"});

    for (const auto& [name, data] : Tu5()) CHECK((ReadHost(versions / "tu5" / name) == data));
    CHECK(Names(versions) == Listed{"tu5"});
}

TEST_CASE("adding a version: Title Update 5 as an Xbox 360 downloads it goes on the copy's own default.xex") {
    TempFolder folder("console");
    const std::string disc_xex = update_test::DiscXex(), xexp = update_test::Xexp(disc_xex);
    const std::string package = update_test::Package(xexp), name = "tu00000001_00000000";
    disc_test::WriteFile(folder.path / "disc" / "default.xex", disc_xex);
    int made = 0;
    const auto base = [&](const fs::path& copy) {
        return UpdateBase{FolderSource(copy), [&](std::span<const uint8_t> xex, std::span<const uint8_t> patch,
                                                  std::vector<uint8_t>& out) {
                              made++;
                              CHECK(std::string(xex.begin(), xex.end()) == disc_xex);
                              CHECK(std::string(patch.begin(), patch.end()) == xexp);
                              const std::string whole = Tu5()["default.xex"];
                              out.assign(whole.begin(), whole.end());
                              return std::string();
                          }};
    };

    // the package, the folders a console keeps it in, and a zip of those
    disc_test::WriteFile(folder.path / "a" / name, package);
    disc_test::WriteFile(folder.path / "b" / "45410914" / "000B0000" / name, package);
    const std::string zip =
        test_zip::StoredZip({{.name = "45410914/000B0000/" + name, .data = package}, {.name = "readme", .data = "hi"}});
    disc_test::WriteFile(folder.path / "RockBand345410914_TU5.zip", zip);
    const fs::path title = folder.path / "b" / "45410914";
    for (const fs::path& picked : {folder.path / "a" / name, folder.path / "a", folder.path / "b", title,
                                   title / "000B0000", folder.path / "RockBand345410914_TU5.zip"}) {
        CAPTURE(picked.string());
        const VersionCandidate found = InspectVersion(picked, base(folder.path / "disc"));
        REQUIRE(found.error == "");
        CHECK(found.version == GameVersion::kTu5);
        CHECK(found.from == picked.filename().string());
        const fs::path versions = folder.path / "versions";
        fs::remove_all(versions);
        REQUIRE(InstallVersion(found, versions, "2026-12-30") == "");
        for (const auto& [file, data] : Tu5()) CHECK((ReadHost(versions / "tu5" / file) == data));
        const auto added = FindAdded(versions, GameVersion::kTu5);
        REQUIRE(added);
        CHECK(added->problem == "");
    }
    CHECK(made == 6);

    // what it can't go on, and what isn't Title Update 5
    const auto refused = [&](const fs::path& picked, const UpdateBase& on, const char* says) {
        const std::string error = InspectVersion(picked, on).error;
        CAPTURE(error);
        CHECK(error.find(says) != std::string::npos);
    };
    refused(folder.path / "a", {}, "Download Title Update 5");
    refused(folder.path / "a", base(folder.path / "nowhere"), "Download Title Update 5");
    Write(folder.path / "updated", Tu5());
    refused(folder.path / "a", base(folder.path / "updated"), "already been updated");
    disc_test::WriteFile(folder.path / "other" / "default.xex", update_test::DiscXex("a different disc's"));
    refused(folder.path / "a", base(folder.path / "other"), "a different one");
    disc_test::WriteFile(folder.path / "four" / name, update_test::Package(update_test::Xexp(disc_xex, 4)));
    refused(folder.path / "four", base(folder.path / "disc"), "Title Update 4");
    disc_test::WriteFile(folder.path / "short" / name, package.substr(0, 0x9000));
    refused(folder.path / "short", base(folder.path / "disc"), "damaged");
    CHECK(made == 6);
    UpdateBase failing = base(folder.path / "disc");
    failing.make_xex = [](auto, auto, auto&) { return std::string("a reason"); };
    refused(folder.path / "a", failing, "a reason");

    // with several, the fifth
    disc_test::WriteFile(folder.path / "four" / "tu00000002_00000000", package);
    CHECK(InspectVersion(folder.path / "four", base(folder.path / "disc")).error == "");
}

TEST_CASE("adding a version: a zip that doesn't unpack, a cancel and a full disk leave the old one") {
    TempFolder folder("failed");
    const fs::path versions = folder.path / "versions";
    Write(folder.path / "old", Tu5("the old one"));
    REQUIRE(Add(folder.path / "old", versions).empty());
    const auto unchanged = [&] {
        CHECK(ReadHost(versions / "tu5" / "gen" / "patch_xbox_0.ark") == "the old one");
        CHECK(Names(versions) == Listed{"tu5"});
    };

    Files next = Tu5("the new one");
    std::string zip = Zip(next);
    // a byte of the archive's data changed: its CRC-32 no longer matches
    zip[zip.find("the new one")] ^= 1;
    disc_test::WriteFile(folder.path / "bad.zip", zip);
    VersionCandidate found = InspectVersion(folder.path / "bad.zip");
    REQUIRE_MESSAGE(found.error.empty(), found.error);
    CHECK_FALSE(InstallVersion(found, versions, "").empty());
    unchanged();

    Write(folder.path / "new", next);
    found = InspectVersion(folder.path / "new");
    CHECK(InstallVersion(found, versions, "", [](uint64_t, uint64_t) { return false; }).find("cancel") !=
          std::string::npos);
    unchanged();

    VersionCandidate huge = found;
    huge.size = uint64_t{1} << 60;
    CHECK(InstallVersion(huge, versions, "").find("space") != std::string::npos);
    unchanged();

    REQUIRE(InstallVersion(found, versions, "").empty());
    CHECK(ReadHost(versions / "tu5" / "gen" / "patch_xbox_0.ark") == "the new one");
    CHECK(Names(versions) == Listed{"tu5"});
}

TEST_CASE("adding a version: the last Deluxe is kept to go back to") {
    TempFolder folder("previous");
    const fs::path versions = folder.path / "versions";
    const auto build = [&](const char* name) { return ReadVersionNote(versions / name).build; };
    for (const char* b : {"r1", "r2", "r3"}) Write(folder.path / b, Deluxe(b));
    REQUIRE(Add(folder.path / "r1", versions).empty());
    CHECK_FALSE(PreviousDeluxe(versions));
    CHECK_FALSE(GoBackToPreviousDeluxe(versions).empty());
    REQUIRE(Add(folder.path / "r2", versions).empty());
    CHECK(build("deluxe") == "r2");
    CHECK(build("deluxe.previous") == "r1");
    REQUIRE(PreviousDeluxe(versions));
    // the same build again doesn't push out the one before it
    REQUIRE(Add(folder.path / "r2", versions).empty());
    CHECK(build("deluxe.previous") == "r1");
    REQUIRE(Add(folder.path / "r3", versions).empty());
    CHECK(build("deluxe") == "r3");
    CHECK(build("deluxe.previous") == "r2");

    CHECK(GoBackToPreviousDeluxe(versions).empty());
    CHECK(build("deluxe") == "r2");
    CHECK(build("deluxe.previous") == "r3");
    CHECK(DeluxeVersionIn(FolderSource(versions / "deluxe")) == "r2");
    CHECK(Names(versions) == Listed{"deluxe", "deluxe.previous"});
}

TEST_CASE("adding a version: closed partway, the next start puts things back") {
    TempFolder folder("recover");
    const fs::path versions = folder.path / "versions";
    // adding stopped while it was unpacking
    Write(versions / "adding.tmp", Tu5());
    Write(versions / "tu5", Tu5());
    disc_test::WriteFile(versions / "download.zip.part", "half");
    RecoverVersions(versions);
    CHECK(Names(versions) == Listed{"tu5"});
    // between the old Deluxe moving away and the new one taking its place
    Write(versions / "deluxe.previous", Deluxe("r1"));
    Write(versions / "adding.tmp", Deluxe("r2"));
    RecoverVersions(versions);
    CHECK(DeluxeVersionIn(FolderSource(versions / "deluxe")) == "r1");
    CHECK(Names(versions) == Listed{"deluxe", "tu5"});
    // going back, with the current one moved away: it returns
    fs::rename(versions / "deluxe", versions / "deluxe.swap");
    Write(versions / "deluxe.previous", Deluxe("r0"));
    RecoverVersions(versions);
    CHECK(DeluxeVersionIn(FolderSource(versions / "deluxe")) == "r1");
    CHECK(DeluxeVersionIn(FolderSource(versions / "deluxe.previous")) == "r0");
    // and with only its last move left
    fs::rename(versions / "deluxe.previous", versions / "deluxe.swap");
    RecoverVersions(versions);
    CHECK(DeluxeVersionIn(FolderSource(versions / "deluxe.previous")) == "r0");
    CHECK(Names(versions) == Listed{"deluxe", "deluxe.previous", "tu5"});
    // nothing there is nothing to do
    RecoverVersions(folder.path / "none");
    CHECK_FALSE(fs::exists(folder.path / "none"));
}
