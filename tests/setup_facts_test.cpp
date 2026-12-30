// Checks what setting the game up reads off the disk (src/Launcher/setup_facts.h),
// with little made-up copies and versions.

#include <doctest/doctest.h>
#include <filesystem>
#include <string>
#include "disc_builder.h"
#include "game_files_builder.h"
#include "src/Content/version_install.h"
#include "src/Launcher/setup_facts.h"

using namespace band3::launcher;
using band3::content::GameVersion;
using band3::content::VersionChoice;
using band3::content::VersionSettings;
using game_test::Files;
namespace fs = std::filesystem;

namespace {

struct Pc {
    fs::path root = fs::temp_directory_path() / "band3_setup_facts_test";
    fs::path versions = root / "game_versions";
    Pc() {
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root);
    }
    ~Pc() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path Folder(const char* name, const Files& files) {
        for (const auto& [file, data] : files) disc_test::WriteFile(root / name / file, data);
        return root / name;
    }
    fs::path Iso(const char* name, const Files& files) {
        const fs::path path = root / name;
        fs::create_directories(path.parent_path());
        disc_test::WriteFile(path, disc_test::Volume(files).bytes());
        return path;
    }
    void Add(const Files& files) {
        const fs::path from = Folder("adding", files);
        REQUIRE(band3::content::InstallVersion(band3::content::InspectVersion(from), versions, "2026-12-29") == "");
        fs::remove_all(from);
    }
    VersionSettings Now(VersionChoice choice = VersionChoice::kAuto) const { return {versions, choice}; }
};

// a disc's files with a version's copied over them
Files Over(const Files& version) {
    Files all = game_test::Disc();
    for (const auto& [name, data] : version) all[name] = data;
    return all;
}

}  // namespace

TEST_CASE("setup: a disc image is used as it is, and needs a version until one's added") {
    Pc pc;
    const fs::path iso = pc.Iso("Rock Band 3.iso", game_test::Disc());
    PickedCopy found = LookAtCopy(iso, pc.Now());
    CHECK(found.problem == "");
    CHECK(found.path == iso);
    CHECK(found.choice.needs_version);
    CHECK_FALSE(found.own);

    pc.Add(game_test::Deluxe());
    found = LookAtCopy(iso, pc.Now());
    CHECK(found.problem == "");
    CHECK_FALSE(found.choice.needs_version);
    CHECK(found.choice.game_version == "deluxe");
    pc.Add(game_test::Tu5());
    CHECK(LookAtCopy(iso, pc.Now()).choice.game_version == "tu5");
    CHECK(LookAtCopy(iso, pc.Now(VersionChoice::kDeluxe)).choice.game_version == "deluxe");

    // the one chosen is damaged: another that's whole, and not a problem of the copy's
    fs::remove(pc.versions / "deluxe" / "gen" / "patch_xbox_0.ark");
    found = LookAtCopy(iso, pc.Now(VersionChoice::kDeluxe));
    CHECK(found.problem == "");
    CHECK(found.choice.game_version == "tu5");
}

TEST_CASE("setup: a copy with its own version plays as it is, and says which that is") {
    Pc pc;
    const fs::path folder = pc.Folder("Rock Band 3", Over(game_test::Deluxe()));
    pc.Add(game_test::Tu5());
    PickedCopy found = LookAtCopy(folder, pc.Now(VersionChoice::kTu5));
    CHECK(found.problem == "");
    CHECK(found.choice.game_version == "auto");
    CHECK(found.own == GameVersion::kDeluxe);
    CHECK(LookAtCopy(pc.Folder("Updated", Over(game_test::Tu5())), pc.Now()).own == GameVersion::kTu5);
}

TEST_CASE("setup: a folder above the game, or one with the .iso in it, is followed to it") {
    Pc pc;
    const fs::path game = pc.Folder("Games/Rock Band 3", game_test::Disc());
    PickedCopy found = LookAtCopy(pc.root / "Games", pc.Now());
    CHECK(found.problem == "");
    CHECK(found.path == game);
    const fs::path iso = pc.Iso("Discs/game.iso", game_test::Disc());
    found = LookAtCopy(pc.root / "Discs", pc.Now());
    CHECK(found.problem == "");
    CHECK(found.path == iso);
}

TEST_CASE("setup: what isn't the game says why") {
    Pc pc;
    disc_test::WriteFile(pc.root / "notes.txt", "hello");
    CHECK(LookAtCopy(pc.root / "notes.txt", pc.Now()).problem.find("isn't a disc image") != std::string::npos);
    CHECK(LookAtCopy(pc.root, pc.Now()).problem.find("Rock Band 3 isn't in there") != std::string::npos);
    Files other = game_test::Disc();
    other["default.xex"] = game_test::XexHeader(0x45410869, 0x100, 0x12345678);
    CHECK(LookAtCopy(pc.Iso("other.iso", other), pc.Now()).problem.find("a different game") != std::string::npos);
    Files cut = game_test::Disc();
    cut.erase("gen/main_xbox_0.ark");
    CHECK(LookAtCopy(pc.Folder("cut", cut), pc.Now()).problem.find("main_xbox_0.ark (missing)") != std::string::npos);
}

TEST_CASE("setup: the versions there are, and the one in use") {
    Pc pc;
    const fs::path iso = pc.Iso("Rock Band 3.iso", game_test::Disc());
    ui::VersionFacts facts = ReadVersionFacts(iso, pc.Now());
    CHECK_FALSE(facts.tu5);
    CHECK_FALSE(facts.deluxe);
    CHECK_FALSE(facts.own);
    CHECK_FALSE(facts.in_use);

    pc.Add(game_test::Deluxe("r1790+a", "old"));
    pc.Add(game_test::Deluxe("r1799+b", "new"));
    facts = ReadVersionFacts(iso, pc.Now());
    REQUIRE(facts.deluxe);
    CHECK(facts.deluxe->build == "r1799");
    CHECK(facts.previous_deluxe == "r1790");
    CHECK(facts.in_use == GameVersion::kDeluxe);
    CHECK_FALSE(facts.in_use_is_own);
    pc.Add(game_test::Tu5());
    CHECK(ReadVersionFacts(iso, pc.Now()).in_use == GameVersion::kTu5);

    // the one chosen is damaged: none is in use
    fs::remove(pc.versions / "tu5" / "default.xex");
    facts = ReadVersionFacts(iso, pc.Now(VersionChoice::kTu5));
    REQUIRE(facts.tu5);
    CHECK(facts.tu5->problem != "");
    CHECK_FALSE(facts.in_use);

    const fs::path own = pc.Folder("Rock Band 3", Over(game_test::Deluxe("r1736+c")));
    facts = ReadVersionFacts(own, pc.Now());
    CHECK(facts.own == GameVersion::kDeluxe);
    CHECK(facts.own_build == "r1736");
    CHECK(facts.in_use == GameVersion::kDeluxe);
    CHECK(facts.in_use_is_own);
    // the added one over it
    facts = ReadVersionFacts(own, pc.Now(VersionChoice::kDeluxe));
    CHECK(facts.own == GameVersion::kDeluxe);
    CHECK_FALSE(facts.in_use_is_own);
}

TEST_CASE("setup: the Deluxe to look for a newer one by") {
    using band3::launcher::ui::DeluxeCommit;
    Pc pc;
    const fs::path disc = pc.Iso("disc.iso", game_test::Disc());
    CHECK(DeluxeCommit(ReadVersionFacts(disc, pc.Now())) == "");
    // the copy's own
    const fs::path own = pc.Folder("own", Over(game_test::Deluxe("r1736+84a0b08")));
    CHECK(DeluxeCommit(ReadVersionFacts(own, pc.Now())) == "84a0b08");
    // the one added comes first: it's what adding a newer one replaces
    pc.Add(game_test::Deluxe("r1799+228fb43"));
    CHECK(DeluxeCommit(ReadVersionFacts(disc, pc.Now())) == "228fb43");
    CHECK(DeluxeCommit(ReadVersionFacts(own, pc.Now())) == "228fb43");
}
