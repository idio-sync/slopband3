// Checks the launcher's startup pieces (src/Launcher/): the game data folder
// check and when the launcher shows.

#include <doctest/doctest.h>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "disc_builder.h"
#include "src/Content/ark_archive.h"
#include "src/Launcher/game_data_check.h"
#include "src/Launcher/launcher_start.h"

namespace fs = std::filesystem;
using namespace band3::launcher;

namespace {

constexpr uint32_t kRb3TitleId = 0x45410914;
constexpr uint32_t kTu5Timestamp = 0x4E60C7FE;
constexpr uint32_t kDiscTimestamp = 0x4C5DE3A7;

// an XEX2 header with only the fields the check reads, where Rock Band 3's has
// them: execution info (key 0x40006) and the PE checksum and timestamp (0x18002)
std::string XexHeader(uint32_t title_id, uint32_t version, uint32_t pe_timestamp,
                      bool with_timestamp = true) {
    std::string h(0x100, '\0');
    auto put = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; i++) h[at + i] = char(v >> (24 - 8 * i));
    };
    put(0x00, 0x58455832);  // "XEX2"
    put(0x08, 0x100);       // the image starts where the header ends
    put(0x14, with_timestamp ? 2 : 1);
    put(0x18, 0x00040006);
    put(0x1C, 0x40);
    put(0x20, 0x00018002);
    put(0x24, 0x60);
    put(0x40 + 4, version);
    put(0x40 + 8, version);
    put(0x40 + 12, title_id);
    put(0x60 + 4, pe_timestamp);
    return h;
}

void WriteFile(const fs::path& path, const std::string& bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

// a version 6 archive header (ark_archive.cpp) listing parts of these names
// and sizes and no files, ciphered as the game's are
std::string ArkHeader(const std::vector<std::pair<std::string, uint32_t>>& parts) {
    std::vector<uint8_t> h;
    auto le32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) h.push_back(uint8_t(v >> (8 * i)));
    };
    le32(6);
    le32(1);
    h.insert(h.end(), 16, 0);
    le32(uint32_t(parts.size()));
    le32(uint32_t(parts.size()));
    for (const auto& part : parts) le32(part.second);
    le32(uint32_t(parts.size()));
    for (const auto& part : parts) {
        const std::string name = "gen/" + part.first;
        le32(uint32_t(name.size()));
        h.insert(h.end(), name.begin(), name.end());
    }
    le32(0);  // checksums
    le32(0);  // the names' blob
    le32(0);  // their offsets
    le32(0);  // files
    std::vector<uint8_t> seeded = {0x67, 0x45, 0x23, 0x01};
    seeded.insert(seeded.end(), h.begin(), h.end());
    const std::vector<uint8_t> ciphered = band3::content::DecryptDtb(seeded);
    return std::string(seeded.begin(), seeded.begin() + 4) + std::string(ciphered.begin(), ciphered.end());
}

}  // namespace

TEST_CASE("the game data check names the first thing missing") {
    const fs::path root = fs::temp_directory_path() / "band3_game_data_test";
    fs::remove_all(root);

    CHECK(CheckGameData(root).problem == GameDataProblem::kFolderMissing);
    CHECK_FALSE(CheckGameData(root).ok);
    CHECK(CheckGameData({}).problem == GameDataProblem::kFolderMissing);

    fs::create_directories(root);
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexMissing);
    // a folder named default.xex isn't the executable
    fs::create_directories(root / "default.xex");
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexMissing);
    fs::remove(root / "default.xex");

    WriteFile(root / "default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp));
    CHECK(CheckGameData(root).problem == GameDataProblem::kArchiveMissing);
    fs::create_directories(root / "gen");
    CHECK(CheckGameData(root).problem == GameDataProblem::kArchiveMissing);

    std::ofstream(root / "gen" / "main_xbox.hdr") << "hdr";
    CHECK(CheckGameData(root).ok);
    CHECK(CheckGameData(root).problem == GameDataProblem::kNone);

    // a file where the folder should be
    CHECK(CheckGameData(root / "default.xex").problem == GameDataProblem::kFolderMissing);
    fs::remove_all(root);
}

TEST_CASE("only Title Update 5's default.xex passes, as vanilla or as Deluxe patched it") {
    const fs::path root = fs::temp_directory_path() / "band3_xex_check_test";
    fs::remove_all(root);
    fs::create_directories(root / "gen");
    WriteFile(root / "gen" / "main_xbox.hdr", "hdr");
    const fs::path xex = root / "default.xex";

    WriteFile(xex, XexHeader(kRb3TitleId, 0x501, kTu5Timestamp));
    CHECK(CheckGameData(root).ok);

    // the disc's: Rock Band 3, but not the build band3 is recompiled from
    WriteFile(xex, XexHeader(kRb3TitleId, 0x1, kDiscTimestamp));
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexWrongVersion);
    // a header without the timestamp can't be told apart from another build
    WriteFile(xex, XexHeader(kRb3TitleId, 0x501, kTu5Timestamp, false));
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexWrongVersion);

    // another game's
    WriteFile(xex, XexHeader(0x4D5307E6, 0x501, kTu5Timestamp));
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexNotRockBand3);
    // not an XEX2 file at all, or cut short
    WriteFile(xex, "MZ not an xex");
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexNotRockBand3);
    WriteFile(xex, XexHeader(kRb3TitleId, 0x501, kTu5Timestamp).substr(0, 0x50));
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexNotRockBand3);
    WriteFile(xex, "");
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexNotRockBand3);

    // the xex is checked before the archives
    WriteFile(xex, XexHeader(kRb3TitleId, 0x1, kDiscTimestamp));
    fs::remove(root / "gen" / "main_xbox.hdr");
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexWrongVersion);
    fs::remove_all(root);
}

TEST_CASE("a copy band3 can't play as it is is named, so the player learns what to do") {
    const fs::path root = fs::temp_directory_path() / "band3_wrong_copy_test";
    fs::remove_all(root);
    fs::create_directories(root);

    // a packed archive, a Games on Demand folder and a disc image: the disc
    // image is named first, as the likeliest
    WriteFile(root / "Rock Band 3.zip", "PK");
    CHECK(CheckGameData(root).problem == GameDataProblem::kPackedArchive);
    fs::create_directories(root / "45410914" / "00007000");
    CHECK(CheckGameData(root).problem == GameDataProblem::kGamesOnDemand);
    WriteFile(root / "Rock Band 3 (USA).ISO", "MICROSOFT*XBOX*MEDIA");
    GameDataCheck image = CheckGameData(root);
    CHECK(image.problem == GameDataProblem::kDiscImageInside);
    CHECK(image.nested == root / "Rock Band 3 (USA).ISO");

    // the image chosen itself: it isn't one inside, and the check says so
    image = CheckGameData(root / "Rock Band 3 (USA).ISO");
    CHECK(image.problem == GameDataProblem::kDiscImage);
    CHECK_FALSE(image.detail.empty());
    CHECK(DescribeCheck(image).find(image.detail) != std::string::npos);
    // the archive chosen itself
    CHECK(CheckGameData(root / "Rock Band 3.zip").problem == GameDataProblem::kPackedArchive);
    // the Games on Demand folders themselves
    CHECK(CheckGameData(root / "45410914").problem == GameDataProblem::kGamesOnDemand);
    CHECK(CheckGameData(root / "45410914" / "00007000").problem == GameDataProblem::kGamesOnDemand);

    // the game one folder down comes before all of those, and says where
    const fs::path game = root / "rb3";
    fs::create_directories(game / "gen");
    WriteFile(game / "gen" / "main_xbox.hdr", "hdr");
    const GameDataCheck check = CheckGameData(root);
    CHECK(check.problem == GameDataProblem::kGameInSubfolder);
    CHECK(check.nested == game);

    // with default.xex there, what's beside it doesn't matter
    WriteFile(root / "default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp));
    CHECK(CheckGameData(root).problem == GameDataProblem::kArchiveMissing);
    fs::remove_all(root);

    // any other file isn't the folder
    fs::create_directories(root);
    WriteFile(root / "notes.txt", "x");
    CHECK(CheckGameData(root / "notes.txt").problem == GameDataProblem::kFolderMissing);
    CHECK(CheckGameData(root).problem == GameDataProblem::kXexMissing);
    fs::remove_all(root);
}

TEST_CASE("an .iso and a Games on Demand copy are checked as a folder is") {
    const fs::path root = fs::temp_directory_path() / "band3_image_check_test";
    fs::remove_all(root);
    disc_test::Files game = {{"default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp)},
                             {"gen/main_xbox.hdr", ArkHeader({{"main_xbox_0.ark", 10}, {"main_xbox_1.ark", 5000}})},
                             {"gen/main_xbox_0.ark", std::string(10, 'a')},
                             {"gen/main_xbox_1.ark", std::string(5000, 'b')}};
    const std::string volume = disc_test::Volume(game).bytes();
    disc_test::WriteFile(root / "game.iso", volume);
    CHECK(CheckGameData(root / "game.iso").ok);
    disc_test::WriteGod(root / "45410914" / "00007000" / "AABB", kRb3TitleId, volume);
    CHECK(CheckGameData(root / "45410914").ok);
    CHECK(CheckGameData(root / "45410914" / "00007000" / "AABB").ok);

    // the disc's own xex
    game["default.xex"] = XexHeader(kRb3TitleId, 0x100, kDiscTimestamp);
    disc_test::WriteFile(root / "disc.iso", disc_test::Volume(game).bytes());
    CHECK(CheckGameData(root / "disc.iso").problem == GameDataProblem::kXexWrongVersion);

    // another game's image
    disc_test::WriteFile(root / "other.iso",
                         disc_test::Volume({{"default.xex", XexHeader(0x45410869, 1, 1)}}).bytes());
    CHECK(CheckGameData(root / "other.iso").problem == GameDataProblem::kXexNotRockBand3);

    // a part of the archive the image hasn't all of
    game["default.xex"] = XexHeader(kRb3TitleId, 0x501, kTu5Timestamp);
    game.erase("gen/main_xbox_1.ark");
    disc_test::WriteFile(root / "part.iso", disc_test::Volume(game).bytes());
    const GameDataCheck part = CheckGameData(root / "part.iso");
    CHECK(part.problem == GameDataProblem::kArchivePartMissing);
    CHECK(part.bad_parts == std::vector<std::string>{"main_xbox_1.ark (missing)"});
    fs::remove_all(root);
}

TEST_CASE("the xex identity is read from the header") {
    const fs::path xex = fs::temp_directory_path() / "band3_xex_identity_test.xex";
    WriteFile(xex, XexHeader(kRb3TitleId, 0x501, kTu5Timestamp));
    const auto id = ReadXexIdentity(xex);
    REQUIRE(id.has_value());
    CHECK(id->title_id == kRb3TitleId);
    CHECK(id->version == 0x501);
    CHECK(id->pe_timestamp == kTu5Timestamp);

    WriteFile(xex, "not an xex");
    CHECK_FALSE(ReadXexIdentity(xex).has_value());
    CHECK_FALSE(ReadXexIdentity(xex.parent_path() / "band3_no_such_file.xex").has_value());
    fs::remove(xex);
}

TEST_CASE("every .ark part the headers list must be there, whole") {
    const fs::path root = fs::temp_directory_path() / "band3_ark_parts_test";
    fs::remove_all(root);
    fs::create_directories(root / "gen");
    WriteFile(root / "default.xex", XexHeader(kRb3TitleId, 0x501, kTu5Timestamp));
    const fs::path gen = root / "gen";
    WriteFile(gen / "main_xbox.hdr", ArkHeader({{"main_xbox_0.ark", 10}, {"main_xbox_1.ark", 20}}));
    WriteFile(gen / "main_xbox_0.ark", std::string(10, 'a'));
    WriteFile(gen / "main_xbox_1.ark", std::string(20, 'b'));
    CHECK(CheckGameData(root).ok);

    // a part gone
    fs::remove(gen / "main_xbox_1.ark");
    GameDataCheck check = CheckGameData(root);
    CHECK(check.problem == GameDataProblem::kArchivePartMissing);
    CHECK(check.bad_parts == std::vector<std::string>{"main_xbox_1.ark (missing)"});
    CHECK(DescribeCheck(check).find("main_xbox_1.ark (missing)") != std::string::npos);

    // shorter than the header says, as a copy stopped partway leaves it
    WriteFile(gen / "main_xbox_1.ark", std::string(5, 'b'));
    check = CheckGameData(root);
    CHECK(check.bad_parts == std::vector<std::string>{"main_xbox_1.ark (cut short)"});
    // bigger is left to the game
    WriteFile(gen / "main_xbox_1.ark", std::string(30, 'b'));
    CHECK(CheckGameData(root).ok);

    // named in another case: the game finds it, so it counts
    fs::rename(gen / "main_xbox_1.ark", gen / "MAIN_XBOX_1.ARK");
    CHECK(CheckGameData(root).ok);

    // the title update's archive is checked as well, after the main one's
    WriteFile(gen / "patch_xbox.hdr", ArkHeader({{"patch_xbox_0.ark", 4}}));
    check = CheckGameData(root);
    CHECK(check.bad_parts == std::vector<std::string>{"patch_xbox_0.ark (missing)"});
    WriteFile(gen / "patch_xbox_0.ark", "abcd");
    fs::remove(gen / "main_xbox_0.ark");
    check = CheckGameData(root);
    CHECK(check.bad_parts == std::vector<std::string>{"main_xbox_0.ark (missing)"});
    WriteFile(gen / "main_xbox_0.ark", std::string(10, 'a'));

    // a header changed in place is read again (one part more: its size changes
    // whatever the file system's clock)
    WriteFile(gen / "main_xbox.hdr",
              ArkHeader({{"main_xbox_0.ark", 10}, {"main_xbox_1.ark", 20}, {"main_xbox_9.ark", 1}}));
    check = CheckGameData(root);
    CHECK(check.bad_parts == std::vector<std::string>{"main_xbox_9.ark (missing)"});

    // a header band3 can't read as Rock Band 3's is left to the game
    WriteFile(gen / "main_xbox.hdr", "not an archive header");
    CHECK(CheckGameData(root).ok);
    fs::remove_all(root);
}

TEST_CASE("only the first few bad parts are named") {
    GameDataCheck check{false, GameDataProblem::kArchivePartMissing};
    for (int i = 0; i < 6; i++) check.bad_parts.push_back("main_xbox_" + std::to_string(i) + ".ark (missing)");
    const std::string text = DescribeCheck(check);
    CHECK(text.find("main_xbox_3.ark (missing) and 2 more.") != std::string::npos);
    CHECK(text.find("main_xbox_4.ark") == std::string::npos);
    // the other problems say what DescribeProblem says
    CHECK(DescribeCheck({false, GameDataProblem::kXexMissing}) == DescribeProblem(GameDataProblem::kXexMissing));
    CHECK(DescribeCheck({}).empty());
}

TEST_CASE("every problem has a description, and none has none") {
    CHECK(std::string(DescribeProblem(GameDataProblem::kNone)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kFolderMissing)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kXexMissing)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kXexNotRockBand3)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kXexWrongVersion)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kArchiveMissing)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kArchivePartMissing)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kDiscImage)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kGamesOnDemand)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kDiscImageInside)).empty());
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kPackedArchive)).empty());
    // band3 plays disc images now: nothing sends the player off to extract one
    for (const GameDataProblem p : {GameDataProblem::kXexMissing, GameDataProblem::kDiscImage,
                                    GameDataProblem::kGamesOnDemand, GameDataProblem::kDiscImageInside}) {
        CHECK(std::string(DescribeProblem(p)).find("extract-xiso") == std::string::npos);
        CHECK(std::string(DescribeProblem(p)).find("god2iso") == std::string::npos);
    }
    CHECK_FALSE(std::string(DescribeProblem(GameDataProblem::kGameInSubfolder)).empty());
    // the heading says what was found, so it doesn't say "not found" over a disc image
    CHECK(std::string(ProblemTitle(GameDataProblem::kFolderMissing)) == "Rock Band 3 not found");
    CHECK(std::string(ProblemTitle(GameDataProblem::kXexWrongVersion)) == "Wrong default.xex");
    CHECK(std::string(ProblemTitle(GameDataProblem::kDiscImage)) == "Disc image can't be read");
    CHECK(std::string(ProblemTitle(GameDataProblem::kDiscImageInside)) == "Choose the .iso itself");
}

TEST_CASE("the launcher shows on a first run, and not once show_launcher is off") {
    StartInputs in;
    CHECK(DecideLauncher(in).show);
    in.show_launcher = false;
    CHECK_FALSE(DecideLauncher(in).show);
}

TEST_CASE("--launcher, Shift and missing game data show it whatever show_launcher says") {
    StartInputs in;
    in.show_launcher = false;
    in.launcher_flag = true;
    CHECK(DecideLauncher(in).show);
    in.launcher_flag = false;
    in.shift_held = true;
    CHECK(DecideLauncher(in).show);
    in.shift_held = false;
    in.game_data_ok = false;
    CHECK(DecideLauncher(in).show);
}

TEST_CASE("a test run shows it only with --launcher, and a relaunch only with --launcher") {
    StartInputs in;
    in.shift_held = true;
    in.game_data_ok = false;
    in.test_port = true;
    CHECK_FALSE(DecideLauncher(in).show);
    // a harness that drives the launcher itself asks for it
    in.launcher_flag = true;
    CHECK(DecideLauncher(in).show);
    in.shift_held = false;
    in.game_data_ok = true;
    in.show_launcher = false;
    CHECK(DecideLauncher(in).show);
    in.test_port = false;
    in.relaunched = true;
    in.launcher_flag = false;
    in.shift_held = true;
    in.show_launcher = true;
    CHECK_FALSE(DecideLauncher(in).show);
    in.test_port = true;
    CHECK_FALSE(DecideLauncher(in).show);
    // an update's restart adds --launcher back (StartAgain drops it), and
    // opens on the hub
    in.launcher_flag = true;
    CHECK(DecideLauncher(in).show);
    in.test_port = false;
    CHECK(DecideLauncher(in).show);
}

TEST_CASE("an update band3 couldn't undo shows the launcher, whatever else says, outside the harness") {
    StartInputs in;
    in.show_launcher = false;
    in.update_unfinished = true;
    CHECK(DecideLauncher(in).show);
    // a relaunch too: the player has to see why Play is refused
    in.relaunched = true;
    CHECK(DecideLauncher(in).show);
    // a harness run has no one to read it
    in.test_port = true;
    CHECK_FALSE(DecideLauncher(in).show);
}

TEST_CASE("every decision says why") {
    StartInputs in;
    CHECK_FALSE(std::string(DecideLauncher(in).reason).empty());
    in.test_port = true;
    CHECK_FALSE(std::string(DecideLauncher(in).reason).empty());
}

TEST_CASE("launcher_window windowed keeps the launcher in a window, and the game has its own mode") {
    for (const bool game_fullscreen : {false, true}) {
        // the game, and a launcher that follows it
        CHECK(WindowFullscreen({.game_fullscreen = game_fullscreen, .launcher_windowed = true}) == game_fullscreen);
        CHECK(WindowFullscreen({.game_fullscreen = game_fullscreen, .launcher_up = true}) == game_fullscreen);
        CHECK_FALSE(WindowFullscreen(
            {.game_fullscreen = game_fullscreen, .launcher_up = true, .launcher_windowed = true}));
    }
}

TEST_CASE("launcher_window's values, and anything else follows the game") {
    CHECK(LauncherWindowed("windowed"));
    CHECK_FALSE(LauncherWindowed("game"));
    CHECK_FALSE(LauncherWindowed(""));
}

TEST_CASE("Play restarts band3 for a new input backend only once it's saved, outside the harness") {
    CHECK(RestartsForInput({.backend_changed = true, .saved = true, .test_port = false}));
    CHECK_FALSE(RestartsForInput({.backend_changed = false, .saved = true, .test_port = false}));
    // the new run reads band3.toml
    CHECK_FALSE(RestartsForInput({.backend_changed = true, .saved = false, .test_port = false}));
    // the harness follows this process
    CHECK_FALSE(RestartsForInput({.backend_changed = true, .saved = true, .test_port = true}));
}

TEST_CASE("Play restarts band3 for a renderer needing the other GPU as for a new input backend") {
    CHECK(RestartsForInput({.saved = true, .gpu_changed = true}));
    CHECK(RestartsForInput({.backend_changed = true, .saved = true, .gpu_changed = true}));
    CHECK_FALSE(RestartsForInput({.saved = false, .gpu_changed = true}));
    CHECK_FALSE(RestartsForInput({.saved = true, .test_port = true, .gpu_changed = true}));
    // another audio output, by the same rules
    CHECK(RestartsForInput({.saved = true, .audio_changed = true}));
    CHECK_FALSE(RestartsForInput({.saved = false, .audio_changed = true}));
    CHECK_FALSE(RestartsForInput({.saved = true, .test_port = true, .audio_changed = true}));
}


// the window's close button (main's OnWindowCloseRequested; on rexglue 0.11
// band3's SDL event filter asks it)
TEST_CASE("the window closes unless an update installs or the launcher has unsaved settings") {
    CHECK(AnswerClose({}) == CloseAnswer::kClose);
    // band3's files are moving: it restarts itself once they're in place
    CHECK(AnswerClose({.installing = true}) == CloseAnswer::kRefuse);
    CHECK(AnswerClose({.installing = true, .editing = true, .unsaved = true}) == CloseAnswer::kRefuse);
    // the launcher asks first
    CHECK(AnswerClose({.editing = true, .unsaved = true}) == CloseAnswer::kAsk);
    CHECK(AnswerClose({.editing = true}) == CloseAnswer::kClose);
    // past Play (or in game) the launcher's settings are saved or gone
    CHECK(AnswerClose({.unsaved = true}) == CloseAnswer::kClose);
}