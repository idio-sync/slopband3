// Checks importing a 360 save (src/Content/save_import.cpp): which files are
// Rock Band 3 saves the game reads, staging one, and putting it in place of
// the current save at startup with a backup of it, and back again.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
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

std::vector<uint8_t> SaveBytes(uint32_t revision, size_t size = 5000, uint8_t fill = 0x5A) {
    std::vector<uint8_t> b(size, fill);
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
                     const std::string& file_name = "save.dat", uint32_t revision = 0x98) {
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

}  // namespace

TEST_CASE("Inspect takes Rock Band 3's 360 save package and reads its save.dat") {
    TempRoot root("band3_save_import_package");
    const auto package = Package(root.path, 0x45410914, 1);
    const Inspection got = Inspect(package.path);
    REQUIRE_MESSAGE(got.ok, got.problem);
    CHECK(got.package);
    CHECK(got.revision == 0x98);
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
    const auto old_save = SaveBytes(0x98, 5000, 0x11);
    const std::vector<uint8_t> old_header(0x148, 0x22);
    Write(package / "save.dat", old_save);
    Write(header, old_header);
    CHECK(SavePackageFolder(root.path) == package);

    REQUIRE(Stage(root.path, SaveBytes(0x98, 6000, 0x33), "my 360 save").empty());
    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    REQUIRE_MESSAGE(result.applied, result.problem);
    CHECK(Read(package / "save.dat") == SaveBytes(0x98, 6000, 0x33));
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
    CHECK(Read(backups[0].folder / "band3" / "save.dat") == SaveBytes(0x98, 6000, 0x33));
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
    const auto old_save = SaveBytes(0x98, 5000, 0x11);
    Write(root.path / kSdkPackage / "save.dat", old_save);
    // where the new save is written first, taken by a folder
    fs::create_directories(root.path / kSdkPackage / "save.dat.new" / "x");
    REQUIRE(Stage(root.path, SaveBytes(0x98, 5000, 0x33), "my 360 save").empty());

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
    Write(root.path / sam_package / "save.dat", SaveBytes(0x98, 5000, 0x11));
    Write(root.path / kSdkPackage / "save.dat", SaveBytes(0x98, 5000, 0x22));
    REQUIRE(Stage(root.path, SaveBytes(0x98, 6000, 0x33), "my 360 save", sam).empty());
    const auto pending = FindPending(root.path);
    REQUIRE(pending.has_value());
    CHECK(pending->xuid == sam);
    const ApplyResult result = ApplyPending(root.path, "2026-11-12_100000");
    REQUIRE(result.applied);
    CHECK(Read(root.path / sam_package / "save.dat") == SaveBytes(0x98, 6000, 0x33));
    CHECK(Read(root.path / kSdkPackage / "save.dat") == SaveBytes(0x98, 5000, 0x22));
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
    CHECK(Read(root.path / kSdkPackage / "save.dat") == SaveBytes(0x98, 5000, 0x11));
}

TEST_CASE("An import staged before profiles goes to the profile folder with the game's content") {
    TempRoot root("band3_save_import_legacy");
    REQUIRE(Stage(root.path, SaveBytes(0x98), "old").empty());
    CHECK(FindPending(root.path)->xuid == 0);
    REQUIRE(ApplyPending(root.path, "2026-11-12_100000").applied);
    CHECK(fs::exists(root.path / kSdkPackage / "save.dat"));
}
