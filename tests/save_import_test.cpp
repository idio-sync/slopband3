// Checks importing a 360 save (src/Content/save_import.cpp): which files are
// Rock Band 3 saves the game reads, staging one, and putting it in place of
// the current save at startup with a backup of it, and back again; and the
// backups each start makes of every profile's save.

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <doctest/doctest.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>
#include "src/Content/save_import.h"
#include "stfs_builder.h"

namespace fs = std::filesystem;
using namespace band3::save_import;

namespace {

struct TempRoot {
    fs::path path;
    explicit TempRoot(const char* name) {
        path = fs::temp_directory_path() / name;
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// a save the game reads: whole at the newest revision, whose size is known
std::vector<uint8_t> SaveBytes(uint32_t revision, uint8_t fill = 0x5A) {
    std::vector<uint8_t> b(revision == kNewestRevision ? size_t(kNewestSaveBytes) : 5000, fill);
    b[0] = uint8_t(revision);
    b[1] = uint8_t(revision >> 8);
    b[2] = 0;
    b[3] = 0;
    return b;
}

void Write(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                std::streamsize(bytes.size()));
}

std::vector<uint8_t> Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// a package with one file at the root, its first bytes the save revision
struct BuiltPackage {
    fs::path path;
    std::vector<uint8_t> save;
};

BuiltPackage Package(const fs::path& folder, uint32_t title, uint32_t type,
                     const std::string& file_name = "save.dat", uint32_t revision = 0x97) {
    using namespace stfs_test;
    const uint32_t sex = 1;
    stfs_test::Built built = Build(sex, 8, {{file_name, 0xFFFF, false, true, {1, 2}, 5000}}, title, type);
    const uint64_t at = kDataStart + uint64_t(DataBlock(1, sex)) * 0x1000;
    built.bytes[at] = uint8_t(revision);
    built.bytes[at + 1] = built.bytes[at + 2] = built.bytes[at + 3] = 0;
    std::vector<uint8_t> save = built.contents.at(file_name);
    save[0] = uint8_t(revision);
    save[1] = save[2] = save[3] = 0;
    const fs::path path = folder / "band3";
    Write(path, built.bytes);
    return {path, save};
}

const fs::path kSdkPackage = fs::path("B13EBABEBABEBABE") / "45410914" / "00000001" / "band3";
const fs::path kSdkHeader = fs::path("B13EBABEBABEBABE") / "45410914" / "Headers" / "00000001" / "band3.header";
const uint64_t kSdk = 0xB13EBABEBABEBABEull;
const uint64_t kSam = 0xE000000000000002ull;
const fs::path kSamPackage = fs::path("E000000000000002") / "45410914" / "00000001" / "band3";

std::string Stamp(int n) {
    std::string minute = std::to_string(n);
    if (minute.size() < 2) minute = "0" + minute;
    return "2026-12-30_10" + minute + "00";
}

// the start's backup of the one profile there is
StartBackup Start(const fs::path& root, const std::string& stamp) {
    const auto done = BackUpSaves(root, stamp);
    REQUIRE(done.size() == 1);
    return done[0];
}

// plays an evening, then starts the game again
StartBackup PlayAndStart(const fs::path& root, int n, const fs::path& package = kSdkPackage) {
    Write(root / package / "save.dat", SaveBytes(0x98, uint8_t(n)));
    const StartBackup done = Start(root, Stamp(n));
    CHECK(done.problem == "");
    return done;
}

std::vector<std::string> Stamps(const fs::path& root) {
    std::vector<std::string> out;
    for (const Backup& b : Backups(root)) out.push_back(b.stamp);
    return out;
}

const fs::path kUnfinished = fs::path("save_backups") / "automatic.incomplete";

}  // namespace

TEST_CASE("Inspect takes Rock Band 3's 360 save package and reads its save.dat") {
    TempRoot root("band3_save_import_package");
    const auto package = Package(root.path, 0x45410914, 1);
    const Inspection got = Inspect(package.path);
    REQUIRE_MESSAGE(got.ok, got.problem);
    CHECK(got.package);
    CHECK(got.revision == 0x97);
    CHECK(got.save == package.save);
}

TEST_CASE("Inspect turns down packages that aren't Rock Band 3's save") {
    TempRoot root("band3_save_import_wrong_package");
    SUBCASE("another Rock Band's") {
        const Inspection got = Inspect(Package(root.path, 0x45410869, 1).path);
        CHECK_FALSE(got.ok);
        CHECK(got.problem.find("Rock Band 2") != std::string::npos);
    }
    SUBCASE("downloadable content") {
        const Inspection got = Inspect(Package(root.path, 0x45410914, 2).path);
        CHECK_FALSE(got.ok);
        CHECK(got.problem.find("not a save") != std::string::npos);
    }
    SUBCASE("no save.dat in it") {
        const Inspection got = Inspect(Package(root.path, 0x45410914, 1, "other.dat").path);
        CHECK_FALSE(got.ok);
        CHECK(got.problem.find("no save.dat") != std::string::npos);
    }
    SUBCASE("a save the game can't read") {
        const Inspection got = Inspect(Package(root.path, 0x45410914, 1, "save.dat", 0x8E).path);
        CHECK_FALSE(got.ok);
        CHECK(got.problem.find("older version") != std::string::npos);
    }
}

TEST_CASE("Inspect takes a loose save.dat the game reads") {
    TempRoot root("band3_save_import_loose");
    const fs::path file = root.path / "save.dat";
    for (uint32_t revision : {0x8Fu, 0x98u}) {
        Write(file, SaveBytes(revision));
        const Inspection got = Inspect(file);
        CHECK_MESSAGE(got.ok, got.problem);
        CHECK_FALSE(got.package);
        CHECK(got.revision == revision);
        CHECK(got.save == SaveBytes(revision));
    }
    Write(file, SaveBytes(0x8E));
    CHECK(Inspect(file).problem.find("older version") != std::string::npos);
    Write(file, SaveBytes(0x99));
    CHECK(Inspect(file).problem.find("newer") != std::string::npos);
    Write(file, {});
    CHECK(Inspect(file).problem.find("too small") != std::string::npos);
    Write(file, std::vector<uint8_t>(64, 'x'));
    CHECK(Inspect(file).problem.find("doesn't look like") != std::string::npos);
    // cut short: the game would load it with whatever was in memory after it
    Write(file, SaveBytes(0x98));
    fs::resize_file(file, kNewestSaveBytes - 1);
    CHECK(Inspect(file).problem.find("isn't whole") != std::string::npos);
    // the right size, but never written
    Write(file, std::vector<uint8_t>(kNewestSaveBytes, 0));
    CHECK(Inspect(file).problem.find("doesn't look like") != std::string::npos);
    Write(file, SaveBytes(0x98));
    fs::resize_file(file, kMaxSaveBytes + 1);
    CHECK(Inspect(file).problem.find("too big") != std::string::npos);
    CHECK_FALSE(Inspect(root.path / "missing").ok);
}

TEST_CASE("An import applies to a new install, with a header and no backup") {
    TempRoot root("band3_save_import_fresh");
    REQUIRE(Stage(root.path, SaveBytes(0x98), "band3 (CON)").empty());
    const auto pending = FindPending(root.path);
    REQUIRE(pending);
    CHECK(pending->source == "band3 (CON)");

    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    CHECK_FALSE(result.nothing);
    REQUIRE_MESSAGE(result.applied, result.problem);
    CHECK(result.backup.empty());
    CHECK(Read(root.path / kSdkPackage / "save.dat") == SaveBytes(0x98));
    CHECK(Read(root.path / kSdkHeader) == SaveHeader());
    CHECK_FALSE(FindPending(root.path));
    CHECK(Backups(root.path).empty());
    CHECK(ApplyPending(root.path, "2026-11-12_100001").nothing);
}

TEST_CASE("An import backs up the save it replaces, and a restore puts it back") {
    TempRoot root("band3_save_import_replace");
    // a profile folder of another XUID is the one the game uses
    const fs::path package = root.path / "E000012345678901" / "45410914" / "00000001" / "band3";
    const fs::path header = root.path / "E000012345678901" / "45410914" / "Headers" / "00000001" / "band3.header";
    const auto old_save = SaveBytes(0x98, 0x11);
    const std::vector<uint8_t> old_header(0x148, 0x22);
    Write(package / "save.dat", old_save);
    Write(header, old_header);
    CHECK(SavePackageFolder(root.path) == package);

    REQUIRE(Stage(root.path, SaveBytes(0x98, 0x33), "my 360 save").empty());
    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    REQUIRE_MESSAGE(result.applied, result.problem);
    CHECK(Read(package / "save.dat") == SaveBytes(0x98, 0x33));
    CHECK(Read(header) == old_header);  // the SDK's own header stays

    auto backups = Backups(root.path);
    REQUIRE(backups.size() == 1);
    CHECK(backups[0].folder == result.backup);
    CHECK(backups[0].stamp == "2026-11-12_100000");
    CHECK(backups[0].size == old_save.size());
    CHECK(backups[0].note == "before importing my 360 save");
    CHECK(Read(result.backup / "band3" / "save.dat") == old_save);
    CHECK(Read(result.backup / "band3.header") == old_header);

    // the same second again gets a folder of its own
    REQUIRE(StageRestore(root.path, backups[0]).empty());
    const ApplyResult restored = ApplyPending(root.path, "2026-11-12_100000");
    REQUIRE_MESSAGE(restored.applied, restored.problem);
    CHECK(Read(package / "save.dat") == old_save);
    backups = Backups(root.path);
    REQUIRE(backups.size() == 2);
    CHECK(backups[0].stamp == "2026-11-12_100000-2");
    CHECK(backups[0].note == "before importing the backup from 2026-11-12_100000");
    CHECK(Read(backups[0].folder / "band3" / "save.dat") == SaveBytes(0x98, 0x33));
}

TEST_CASE("A staged import cut short isn't applied") {
    TempRoot root("band3_save_import_partial");
    Write(root.path / "save_import" / "pending" / "save.dat", SaveBytes(0x98));
    CHECK_FALSE(FindPending(root.path));
    CHECK(ApplyPending(root.path, "2026-11-12_100000").nothing);
    CHECK_FALSE(fs::exists(root.path / kSdkPackage));
}

TEST_CASE("An import that can't be put in place leaves the save as it was") {
    TempRoot root("band3_save_import_failed");
    const auto old_save = SaveBytes(0x98, 0x11);
    Write(root.path / kSdkPackage / "save.dat", old_save);
    // where the new save is written first, taken by a folder
    fs::create_directories(root.path / kSdkPackage / "save.dat.new" / "x");
    REQUIRE(Stage(root.path, SaveBytes(0x98, 0x33), "my 360 save").empty());

    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    CHECK_FALSE(result.applied);
    CHECK_FALSE(result.problem.empty());
    CHECK(Read(root.path / kSdkPackage / "save.dat") == old_save);
    CHECK(FindPending(root.path));
    CHECK(LastProblem(root.path) == result.problem);

    CHECK(CancelPending(root.path));
    CHECK_FALSE(FindPending(root.path));
    CHECK(LastProblem(root.path).empty());
}

TEST_CASE("Stage turns down a save the game can't read") {
    TempRoot root("band3_save_import_stage");
    CHECK_FALSE(Stage(root.path, SaveBytes(0x99), "x").empty());
    CHECK_FALSE(FindPending(root.path));
}

TEST_CASE("An import into another profile goes to its folder, and its backup remembers whose it was") {
    TempRoot root("band3_save_import_profile");
    const uint64_t sam = 0xE000000000000002ull;
    const fs::path sam_package = fs::path("E000000000000002") / "45410914" / "00000001" / "band3";
    // Sam's own save, and the SDK profile's, which stays as it is
    Write(root.path / sam_package / "save.dat", SaveBytes(0x98, 0x11));
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0x22));
    REQUIRE(Stage(root.path, SaveBytes(0x98, 0x33), "my 360 save", sam).empty());
    const auto pending = FindPending(root.path);
    REQUIRE(pending.has_value());
    CHECK(pending->xuid == sam);
    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    REQUIRE(result.applied);
    CHECK(Read(root.path / sam_package / "save.dat") == SaveBytes(0x98, 0x33));
    CHECK(Read(root.path / kSdkPackage / "save.dat") == SaveBytes(0x98, 0x22));
    // a new profile's folder gets the header the SDK lists saves by
    CHECK(fs::exists(root.path / "E000000000000002" / "45410914" / "Headers" / "00000001" / "band3.header"));

    const auto backups = Backups(root.path);
    REQUIRE(backups.size() == 1);
    CHECK(backups[0].xuid == sam);
    // restored into the profile it came from unless told otherwise
    REQUIRE(StageRestore(root.path, backups[0]).empty());
    CHECK(FindPending(root.path)->xuid == sam);
    REQUIRE(StageRestore(root.path, backups[0], 0xB13EBABEBABEBABEull).empty());
    CHECK(FindPending(root.path)->xuid == 0xB13EBABEBABEBABEull);
    REQUIRE(ApplyPending(root.path, "2026-11-12_100001").applied);
    CHECK(Read(root.path / kSdkPackage / "save.dat") == SaveBytes(0x98, 0x11));
}

TEST_CASE("An import staged before profiles goes to the profile folder with the game's content") {
    TempRoot root("band3_save_import_legacy");
    REQUIRE(Stage(root.path, SaveBytes(0x98), "old").empty());
    CHECK(FindPending(root.path)->xuid == 0);
    REQUIRE(ApplyPending(root.path, "2026-11-12_100000").applied);
    CHECK(fs::exists(root.path / kSdkPackage / "save.dat"));
}

TEST_CASE("A start backs up a profile's save, with when it was written") {
    TempRoot root("band3_save_backup_first");
    CHECK(BackUpSaves(root.path, Stamp(1)).empty());  // no profile yet
    fs::create_directories(root.path / kSdkPackage);
    CHECK(BackUpSaves(root.path, Stamp(1)).empty());  // nor a save
    CHECK_FALSE(fs::exists(root.path / "save_backups"));

    const auto save = SaveBytes(0x98, 0x11);
    const fs::path file = root.path / kSdkPackage / "save.dat";
    Write(file, save);
    Write(root.path / kSdkHeader, SaveHeader());
    const auto written = fs::file_time_type::clock::now() - std::chrono::hours(50);
    fs::last_write_time(file, written);
    const StartBackup done = Start(root.path, Stamp(1));
    CHECK(done.problem == "");
    CHECK(done.xuid == kSdk);
    CHECK_FALSE(done.damaged);

    const auto backups = Backups(root.path);
    REQUIRE(backups.size() == 1);
    CHECK(backups[0].folder == done.folder);
    CHECK(backups[0].stamp == Stamp(1));
    CHECK(backups[0].xuid == kSdk);
    CHECK(backups[0].automatic == 1);
    CHECK(backups[0].size == save.size());
    CHECK(Read(done.folder / "band3" / "save.dat") == save);
    CHECK(Read(done.folder / "band3.header") == SaveHeader());
    // when it was saved, not when it was copied
    CHECK(backups[0].written.size() == Stamp(1).size());
    CHECK(backups[0].written < NowStamp());
    CHECK(backups[0].written.substr(0, 10) != NowStamp().substr(0, 10));
    // the save itself is only read
    CHECK(Read(file) == save);
    CHECK(fs::exists(root.path / kUnfinished) == false);
}

TEST_CASE("A start without playing makes no backup, and one after playing does") {
    TempRoot root("band3_save_backup_unchanged");
    PlayAndStart(root.path, 1);
    for (int n = 2; n < 14; n++) {
        const StartBackup done = Start(root.path, Stamp(n));
        CHECK(done.folder.empty());
        CHECK(done.problem == "");
    }
    CHECK(Stamps(root.path) == std::vector<std::string>{Stamp(1)});
    CHECK_FALSE(PlayAndStart(root.path, 14).folder.empty());
    CHECK(Stamps(root.path) == std::vector<std::string>{Stamp(14), Stamp(1)});
}

namespace {

// a save whose scores are all `score`, saved with `seed` as the game does
std::vector<uint8_t> ScrambledSave(int32_t seed, uint8_t score, uint8_t fill = 0x33) {
    std::vector<uint8_t> save = SaveBytes(kNewestRevision, fill);
    for (int i = 0; i < 4; i++) save[kScoresAt + size_t(i)] = uint8_t(uint32_t(seed) >> (8 * i));
    // the "minimal standard" generator, worked out the plain way
    uint64_t state = uint64_t(seed);
    for (size_t i = 0; i < kScoresBytes; i++) {
        state = state * 16807 % 0x7FFFFFFF;
        save[kScoresAt + 4 + i] = uint8_t(score ^ uint8_t(state));
    }
    return save;
}

}

TEST_CASE("A save written again with nothing played holds the same, though its scores' bytes differ") {
    const auto save = ScrambledSave(1, 7);
    // the generator's first numbers from 1: 16807, 282475249, 1622650073
    CHECK(save[kScoresAt + 4] == (7 ^ 0xA7));
    CHECK(save[kScoresAt + 5] == (7 ^ 0xF1));
    CHECK(save[kScoresAt + 6] == (7 ^ 0xD9));
    const auto again = ScrambledSave(1234567890, 7);
    CHECK(save != again);
    CHECK(SameProgress(save, save));
    CHECK(SameProgress(save, again));
    // another score, the first or the last byte of them
    for (const size_t at : {kScoresAt + 4, kScoresAt + 4 + kScoresBytes - 1}) {
        auto played = again;
        played[at] ^= 1;
        CHECK_FALSE(SameProgress(save, played));
    }
    // anything else, right before the scores and right after
    for (const size_t at : {size_t(4), kScoresAt - 1, kScoresAt + 4 + kScoresBytes, size_t(kNewestSaveBytes - 1)}) {
        auto played = again;
        played[at] ^= 1;
        CHECK_FALSE(SameProgress(save, played));
    }
    // an older revision's scores are somewhere else
    auto older_a = save, older_b = again;
    older_a[0] = older_b[0] = 0x97;
    CHECK_FALSE(SameProgress(older_a, older_b));
    CHECK(SameProgress(older_a, older_a));
    CHECK_FALSE(SameProgress(save, std::span(again).first(again.size() - 1)));
    CHECK_FALSE(SameProgress(save, {}));
}

TEST_CASE("Starts that save again without playing push no backup out") {
    TempRoot root("band3_save_backup_rewritten");
    const fs::path file = root.path / kSdkPackage / "save.dat";
    Write(file, ScrambledSave(1, 7));
    CHECK_FALSE(Start(root.path, Stamp(1)).folder.empty());
    for (int n = 2; n < 14; n++) {
        Write(file, ScrambledSave(n * 1000, 7));
        const StartBackup done = Start(root.path, Stamp(n));
        CHECK(done.folder.empty());
        CHECK(done.problem == "");
    }
    CHECK(Stamps(root.path) == std::vector<std::string>{Stamp(1)});
    Write(file, ScrambledSave(99, 8));
    CHECK_FALSE(Start(root.path, Stamp(14)).folder.empty());
    CHECK(Stamps(root.path) == std::vector<std::string>{Stamp(14), Stamp(1)});
}

TEST_CASE("A save an import has just backed up isn't backed up again") {
    TempRoot root("band3_save_backup_same_as_import");
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0x11));
    REQUIRE(Stage(root.path, SaveBytes(0x98, 0x33), "my 360 save").empty());
    const ApplyResult applied = ApplyPending(root.path, Stamp(1));
    REQUIRE(applied.applied);
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0x11));
    CHECK(Start(root.path, Stamp(2)).folder.empty());
    // the one imported is another save, in the same second too
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0x33));
    CHECK(Start(root.path, Stamp(1)).folder.filename() == Stamp(1) + "-2");
}

TEST_CASE("Of the automatic backups the newest ten stay") {
    TempRoot root("band3_save_backup_ten");
    for (int n = 1; n <= 10; n++) CHECK(PlayAndStart(root.path, n).deleted == 0);
    CHECK(Backups(root.path).size() == 10);
    CHECK(PlayAndStart(root.path, 11).deleted == 1);
    auto stamps = Stamps(root.path);
    REQUIRE(stamps.size() == 10);
    CHECK(stamps.front() == Stamp(11));
    CHECK(stamps.back() == Stamp(2));
    CHECK_FALSE(fs::exists(root.path / kUnfinished));

    // a clock set back: the new one is still the newest, and the oldest goes
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0x77));
    const StartBackup early = Start(root.path, "2001-01-01_000000");
    CHECK(early.deleted == 1);
    stamps = Stamps(root.path);
    REQUIRE(stamps.size() == 10);
    CHECK(stamps.back() == "2001-01-01_000000");
    CHECK(stamps[8] == Stamp(3));
    CHECK(Start(root.path, "2001-01-02_000000").folder.empty());
}

TEST_CASE("Only automatic backups are ever deleted") {
    TempRoot root("band3_save_backup_kept");
    const fs::path backups = root.path / "save_backups";
    // from before there were automatic ones, one with the profile and one without
    Write(backups / "2026-01-01_000000" / "band3" / "save.dat", SaveBytes(0x98, 0xA0));
    Write(backups / "2026-01-02_000000" / "band3" / "save.dat", SaveBytes(0x98, 0xA1));
    std::ofstream(backups / "2026-01-02_000000" / "xuid.txt") << "B13EBABEBABEBABE";
    // a deleted profile's folder, and something of the player's own
    Write(backups / "2026-01-03_000000-E000000000000009" / "45410914" / "00000001" / "band3" / "save.dat",
          SaveBytes(0x98, 0xA2));
    Write(backups / "notes" / "a.txt", {1, 2, 3});
    // a marker that isn't band3's
    Write(backups / "2026-01-04_000000" / "band3" / "save.dat", SaveBytes(0x98, 0xA3));
    std::ofstream(backups / "2026-01-04_000000" / "xuid.txt") << "B13EBABEBABEBABE";
    std::ofstream(backups / "2026-01-04_000000" / "automatic.txt");
    // an import's
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0xA4));
    REQUIRE(Stage(root.path, SaveBytes(0x98, 0xA5), "my 360 save").empty());
    const ApplyResult applied = ApplyPending(root.path, "2026-01-05_000000");
    REQUIRE(applied.applied);
    CHECK_FALSE(Backups(root.path)[0].automatic.has_value());
    CHECK(Backups(root.path)[0].written.size() == Stamp(1).size());

    int deleted = 0;
    for (int n = 1; n <= 25; n++) deleted += PlayAndStart(root.path, n).deleted;
    CHECK(deleted == 15);
    const auto left = Backups(root.path);
    CHECK(std::ranges::count_if(left, [](const Backup& b) { return b.automatic.has_value(); }) == 10);
    CHECK(left.size() == 14);
    for (const char* name : {"2026-01-01_000000", "2026-01-02_000000", "2026-01-04_000000", "2026-01-05_000000"}) {
        CHECK(fs::exists(backups / name / "band3" / "save.dat"));
    }
    CHECK(fs::exists(backups / "2026-01-03_000000-E000000000000009" / "45410914"));
    CHECK(fs::exists(backups / "notes" / "a.txt"));
}

TEST_CASE("Each profile keeps its own ten") {
    TempRoot root("band3_save_backup_profiles");
    Write(root.path / kSamPackage / "save.dat", SaveBytes(0x98, 0xEE));
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 0));
    auto done = BackUpSaves(root.path, Stamp(0));
    REQUIRE(done.size() == 2);
    CHECK(done[0].folder.filename() == Stamp(0));
    CHECK(done[1].folder.filename() == Stamp(0) + "-2");
    for (int n = 1; n <= 12; n++) {
        Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, uint8_t(n)));
        for (const StartBackup& b : BackUpSaves(root.path, Stamp(n))) {
            CHECK(b.problem == "");
            CHECK(b.folder.empty() == (b.xuid == kSam));
        }
    }
    const auto backups = Backups(root.path);
    CHECK(std::ranges::count(backups, kSdk, &Backup::xuid) == 10);
    CHECK(std::ranges::count(backups, kSam, &Backup::xuid) == 1);
}

TEST_CASE("A damaged save isn't backed up and pushes no backup out") {
    TempRoot root("band3_save_backup_damaged");
    for (int n = 1; n <= 10; n++) PlayAndStart(root.path, n);
    const auto before = Stamps(root.path);
    const fs::path file = root.path / kSdkPackage / "save.dat";
    SUBCASE("empty") { Write(file, {}); }
    SUBCASE("zeroes") { Write(file, std::vector<uint8_t>(kNewestSaveBytes, 0)); }
    SUBCASE("cut short") {
        Write(file, SaveBytes(0x98, 0x44));
        fs::resize_file(file, 1 << 20);
    }
    SUBCASE("too big") {
        Write(file, SaveBytes(0x98, 0x44));
        fs::resize_file(file, kMaxSaveBytes + 1);
    }
    const StartBackup done = Start(root.path, Stamp(20));
    CHECK(done.damaged);
    CHECK_FALSE(done.problem.empty());
    CHECK(done.folder.empty());
    CHECK(done.deleted == 0);
    CHECK(Stamps(root.path) == before);
}

TEST_CASE("A backup a start didn't finish isn't one, and goes at the next") {
    TempRoot root("band3_save_backup_unfinished");
    Write(root.path / kUnfinished / "band3" / "save.dat", SaveBytes(0x98, 0x99));
    std::ofstream(root.path / kUnfinished / "automatic.txt") << 7;
    CHECK(Backups(root.path).empty());
    // others' unfinished work isn't touched
    Write(root.path / "save_backups" / "automatic.incomplete.old" / "a.txt", {1});
    PlayAndStart(root.path, 1);
    CHECK_FALSE(fs::exists(root.path / kUnfinished));
    CHECK(Stamps(root.path) == std::vector<std::string>{Stamp(1)});
    CHECK(fs::exists(root.path / "save_backups" / "automatic.incomplete.old" / "a.txt"));

    // also when there's nothing new to back up
    Write(root.path / kUnfinished / "band3" / "save.dat", SaveBytes(0x98, 0x99));
    CHECK(Start(root.path, Stamp(2)).folder.empty());
    CHECK_FALSE(fs::exists(root.path / kUnfinished));
}

TEST_CASE("A backup that fails leaves the save and the older backups as they were") {
    TempRoot root("band3_save_backup_failed");
    for (int n = 1; n <= 10; n++) PlayAndStart(root.path, n);
    const auto before = Stamps(root.path);
    const auto save = SaveBytes(0x98, 0x55);
    const fs::path file = root.path / kSdkPackage / "save.dat";
    Write(file, save);
    SUBCASE("nowhere to make it") {
        // a file, so not a start's leftover: it stays
        Write(root.path / kUnfinished, {1, 2, 3});
        const StartBackup done = Start(root.path, Stamp(11));
        CHECK_FALSE(done.problem.empty());
        CHECK(done.folder.empty());
        CHECK(Read(root.path / kUnfinished) == std::vector<uint8_t>{1, 2, 3});
        fs::remove(root.path / kUnfinished);
    }
#ifdef _WIN32
    SUBCASE("a file of the package that's locked, partway through") {
        Write(root.path / kSdkPackage / "zz_locked", {1});
        const HANDLE locked = CreateFileW((root.path / kSdkPackage / "zz_locked").c_str(), GENERIC_READ, 0,
                                          nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(locked != INVALID_HANDLE_VALUE);
        const StartBackup done = Start(root.path, Stamp(11));
        CloseHandle(locked);
        CHECK_FALSE(done.problem.empty());
        CHECK_FALSE(done.damaged);
        CHECK(done.folder.empty());
        CHECK_FALSE(fs::exists(root.path / kUnfinished));
    }
    SUBCASE("the save locked") {
        const HANDLE locked =
            CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(locked != INVALID_HANDLE_VALUE);
        const StartBackup done = Start(root.path, Stamp(11));
        CloseHandle(locked);
        CHECK_FALSE(done.problem.empty());
        CHECK_FALSE(done.damaged);
        CHECK(done.folder.empty());
    }
#endif
    CHECK(Read(file) == save);
    CHECK(Stamps(root.path) == before);
    // and the next start makes it
    CHECK_FALSE(Start(root.path, Stamp(12)).folder.empty());
    CHECK(Stamps(root.path).size() == 10);
}

TEST_CASE("save_backups that can't be made leaves the save alone") {
    TempRoot root("band3_save_backup_no_folder");
    const auto save = SaveBytes(0x98, 0x55);
    Write(root.path / kSdkPackage / "save.dat", save);
    Write(root.path / "save_backups", {1});
    const auto done = BackUpSaves(root.path, Stamp(1));
    REQUIRE_FALSE(done.empty());
    CHECK_FALSE(done.back().problem.empty());
    CHECK(done.back().folder.empty());
    CHECK(Read(root.path / kSdkPackage / "save.dat") == save);
    CHECK(Read(root.path / "save_backups") == std::vector<uint8_t>{1});
}

TEST_CASE("An automatic backup is restored like any other, and the save it replaces kept") {
    TempRoot root("band3_save_backup_restore");
    PlayAndStart(root.path, 1, kSamPackage);
    PlayAndStart(root.path, 2, kSamPackage);
    const auto backups = Backups(root.path);
    REQUIRE(backups.size() == 2);
    const auto played = SaveBytes(0x98, 0x66);
    Write(root.path / kSamPackage / "save.dat", played);
    REQUIRE(StageRestore(root.path, backups[1]).empty());
    const ApplyResult restored = ApplyPending(root.path, Stamp(3));
    REQUIRE_MESSAGE(restored.applied, restored.problem);
    CHECK(Read(root.path / kSamPackage / "save.dat") == SaveBytes(0x98, 1));
    CHECK(Read(restored.backup / "band3" / "save.dat") == played);
    CHECK_FALSE(fs::exists(restored.backup / "automatic.txt"));
}

TEST_CASE("The restore list says when a save is from, whose, and why it was kept") {
    Backup b;
    b.stamp = "2026-12-30_180001-2";
    b.written = "2026-12-29_211405";
    b.automatic = 4;
    CHECK(Describe(b, "Sam").label == "Saved 2026-12-29 21:14:05 (Sam)");
    CHECK(Describe(b, "").label == "Saved 2026-12-29 21:14:05");
    CHECK(Describe(b, "").detail == "Automatic backup, made 2026-12-30 18:00:01");
    b.automatic.reset();
    b.note = "before importing my 360 save";
    CHECK(Describe(b, "").detail == "Backup before importing my 360 save, made 2026-12-30 18:00:01");
    // one from before that was kept
    b.written.clear();
    b.stamp = "2026-11-12_143005";
    CHECK(Describe(b, "").label == "Backed up 2026-11-12 14:30:05");
    CHECK(Describe(b, "").detail == "Backup before importing my 360 save");
}
