// Checks what an in-place update tells the player at the next start
// (src/Net/update_notice.h): the notices' text, update/notice.txt shown once,
// update/state.toml read for Go back, and state.toml's dates.

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <random>
#include <string>
#include <system_error>
#include "src/Net/update_notice.h"

using namespace band3::update;
namespace fs = std::filesystem;

namespace {

// a folder of its own under the system's temporary one, deleted after
struct TempRoot {
    fs::path path;
    TempRoot() {
        std::random_device random;
        path = fs::temp_directory_path() / ("band3_notice_test_" + std::to_string(random()));
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void Write(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

}

TEST_CASE("the notices name the commit as the nightlies do, by its first 7 hex digits") {
    CHECK(ShortCommit("abc1234def5678") == "abc1234");
    CHECK(ShortCommit("abc12") == "abc12");
    CHECK(UpdatedNotice("abc1234def") == "Updated to abc1234");
    CHECK(BackNotice("def5678") == "Back on def5678");
    CHECK(RecoveredNotice("1234567aaa") == "The last update didn't finish; band3 is back on 1234567");
    // a build whose README.txt names no commit
    CHECK(RecoveredNotice("") == "The last update didn't finish; band3 is back on the build it had before");
}

TEST_CASE("an update band3 couldn't undo says what to do by hand") {
    CHECK(UnrecoveredNotice() ==
          "An update was cut off and band3 couldn't put its files back. Unpack a nightly's zip over "
          "band3's folder, delete update/swap.toml there, then start band3 again.");
}

TEST_CASE("only an executable under its own name updates itself") {
    CHECK(IsExecutableName("band3.exe", "band3.exe", true));
    // Windows' names ignore case
    CHECK(IsExecutableName("BAND3.EXE", "band3.exe", true));
    CHECK(IsExecutableName("Band3.exe", "band3.exe", true));
    CHECK_FALSE(IsExecutableName("band3-old.exe", "band3.exe", true));
    CHECK_FALSE(IsExecutableName("band3 (1).exe", "band3.exe", true));
    CHECK_FALSE(IsExecutableName("", "band3.exe", true));
    CHECK(IsExecutableName("band3", "band3", false));
    // Linux's don't
    CHECK_FALSE(IsExecutableName("Band3", "band3", false));
    CHECK_FALSE(IsExecutableName("band3.bin", "band3", false));
}

TEST_CASE("a failed or cancelled update's download is deleted, and nothing else") {
    TempRoot root;
    Write(root.path / "update" / "download.zip", "zip");
    Write(root.path / "update" / "download.zip.part", "part");
    Write(root.path / "update" / "state.toml", "previous = 'abc1234'");
    Write(root.path / "update" / "previous" / "band3.exe", "old");
    DeleteDownload(root.path);
    CHECK_FALSE(fs::exists(root.path / "update" / "download.zip"));
    CHECK_FALSE(fs::exists(root.path / "update" / "download.zip.part"));
    CHECK(fs::exists(root.path / "update" / "state.toml"));
    CHECK(fs::exists(root.path / "update" / "previous" / "band3.exe"));
    // nothing to delete is fine
    DeleteDownload(root.path);
}

TEST_CASE("a swap.toml left in update/ means an update wasn't undone") {
    TempRoot root;
    CHECK_FALSE(SwapUnfinished(root.path));
    Write(root.path / "update" / "swap.toml", "");
    CHECK(SwapUnfinished(root.path));
}

TEST_CASE("a notice is shown once: taken, it's gone") {
    TempRoot root;
    CHECK_FALSE(TakeNotice(root.path));
    REQUIRE(WriteNotice(root.path, "Updated to abc1234"));
    CHECK(fs::exists(root.path / "update" / "notice.txt"));
    CHECK(TakeNotice(root.path) == "Updated to abc1234");
    CHECK_FALSE(fs::exists(root.path / "update" / "notice.txt"));
    CHECK_FALSE(TakeNotice(root.path));
    // a newer one replaces one not shown yet
    REQUIRE(WriteNotice(root.path, "Updated to abc1234"));
    REQUIRE(WriteNotice(root.path, "Back on def5678"));
    CHECK(TakeNotice(root.path) == "Back on def5678");
}

TEST_CASE("a notice's first line is taken, without a CR, and a blank one isn't shown") {
    TempRoot root;
    Write(root.path / "update" / "notice.txt", "Back on def5678\r\nsomething else\n");
    CHECK(TakeNotice(root.path) == "Back on def5678");
    Write(root.path / "update" / "notice.txt", "  \n");
    CHECK_FALSE(TakeNotice(root.path));
    // deleted all the same
    CHECK_FALSE(fs::exists(root.path / "update" / "notice.txt"));
}

TEST_CASE("Go back reads update/state.toml") {
    TempRoot root;
    CHECK_FALSE(ReadInstalledState(root.path));
    CHECK_FALSE(CanGoBack(ReadInstalledState(root.path)));
    Write(root.path / "update" / "state.toml",
          WriteState({.previous = "abc1234", .current = "def5678", .date = "2026-11-17", .complete = true}));
    const auto state = ReadInstalledState(root.path);
    REQUIRE(state);
    CHECK(state->previous == "abc1234");
    CHECK(state->current == "def5678");
    CHECK(CanGoBack(state));
    // a swap under way marks it incomplete: nothing to go back to
    Write(root.path / "update" / "state.toml",
          WriteState({.previous = "abc1234", .current = "def5678", .date = "2026-11-17", .complete = false}));
    CHECK_FALSE(CanGoBack(ReadInstalledState(root.path)));
    Write(root.path / "update" / "state.toml", "not = [toml");
    CHECK_FALSE(ReadInstalledState(root.path));
}

TEST_CASE("state.toml's date is the day in UTC") {
    using namespace std::chrono;
    const sys_days day = year{2026} / November / 17;
    CHECK(DateOf(day) == "2026-11-17");
    CHECK(DateOf(day + hours(23) + minutes(59)) == "2026-11-17");
    CHECK(DateOf(sys_days(year{2027} / January / 1)) == "2027-01-01");
}
