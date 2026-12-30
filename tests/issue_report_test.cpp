// Checks src/issue_report.h: the links to GitHub's new-issue page that the
// crash notice and the Report a Bug buttons open, filled in from the crash
// report or the setup, the player's account name out of them and kept short
// enough for GitHub.

#include <doctest/doctest.h>
#include <string>
#include "src/issue_report.h"

using namespace band3::issue_report;
namespace crash_report = band3::crash_report;

namespace {

bool Has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a query value is percent-encoded but for the unreserved characters") {
    CHECK(Encode("aZ09-._~") == "aZ09-._~");
    CHECK(Encode("a b\n#&=+/") == "a%20b%0A%23%26%3D%2B%2F");
    CHECK(Encode("\xE2\x80\xA6") == "%E2%80%A6");
}

TEST_CASE("the player's account name is taken out of paths") {
    CHECK(ScrubUserPaths("C:\\Users\\Sam Smith\\band3\\logs") == "C:\\Users\\<user>\\band3\\logs");
    CHECK(ScrubUserPaths("c:/users/sam/x.txt") == "c:/users/<user>/x.txt");
    CHECK(ScrubUserPaths("/home/sam/band3/logs/crash.txt") == "/home/<user>/band3/logs/crash.txt");
    CHECK(ScrubUserPaths("\"C:\\Users\\sam\" and C:\\Users\\kim\n") ==
          "\"C:\\Users\\<user>\" and C:\\Users\\<user>\n");
    // nothing that isn't a home folder
    CHECK(ScrubUserPaths("band3.exe+0x478F921\nUsers: 2") == "band3.exe+0x478F921\nUsers: 2");
    CHECK(ScrubUserPaths("D:\\Usersguide\\a") == "D:\\Usersguide\\a");
    CHECK(ScrubUserPaths("C:\\Users\\") == "C:\\Users\\");
}

TEST_CASE("an issue link names the form, the title and the fields") {
    const std::string url = IssueUrl("owner/repo", "bug.yml", "A title", {{"one", "1 2"}, {"two", "x"}});
    CHECK(url == "https://github.com/owner/repo/issues/new?template=bug.yml&title=A%20title&one=1%202&two=x");
    CHECK(IssueUrl("owner/repo", "bug.yml", "", {}) == "https://github.com/owner/repo/issues/new?template=bug.yml");
}

TEST_CASE("a long last field is cut at a line's end to keep the link short") {
    std::string value;
    for (int i = 0; i < 2000; i++) value += "  #" + std::to_string(i) + " band3.exe+0x478F921\n";
    const std::string url = IssueUrl("owner/repo", "crash.yml", "t", {{"details", value}});
    CHECK(url.size() <= kMaxUrl);
    CHECK(url.size() > kMaxUrl - 200);
    CHECK(Has(url, Encode("  #0 band3.exe+0x478F921\n")));
    CHECK_FALSE(Has(url, Encode("#1999 ")));
    // the last line kept is whole, then the note
    const std::string note = Encode("\n[cut short: the rest is in the attached files]");
    REQUIRE(url.size() > note.size());
    CHECK(url.substr(url.size() - note.size()) == note);
    CHECK(url.substr(url.size() - note.size() - 3, 3) == "%0A");
}

TEST_CASE("a crash's issue names the kind and build and carries the report") {
    crash_report::LastCrash crash;
    crash.report = "C:\\Users\\Sam\\band3\\logs\\crash-20261006-100533-1234.txt";
    crash.kind = crash_report::Kind::kGpuHang;
    crash.renderer = "native";
    crash.build = "v1.2-3-gabc";
    const std::string report =
        "=== band3 v1.2-3-gabc | band3.exe 6ac5002d | started 2026-10-06 10:05:33 UTC | pid 1234 ===\n"
        "[crash-trace] abort() on thread 1\n  #00 band3.exe+0x10\n";
    const std::string url = CrashUrl("owner/repo", crash, report);
    CHECK(Has(url, "https://github.com/owner/repo/issues/new?template=crash.yml&title="));
    CHECK(Has(url, Encode("Crash: the graphics card stopped responding (v1.2-3-gabc)")));
    CHECK(Has(url, "&details=" + Encode("OS: " + std::string(kOs) + "\nKind: gpu-hang\n"
                                        "Report: crash-20261006-100533-1234.txt\n\n" + report)));
    CHECK_FALSE(Has(url, "Sam"));
}

TEST_CASE("a bug's issue gives the setup, unknown where nothing's known") {
    const std::string url = BugUrl("owner/repo", {.build = "v1.2", .renderer = "native", .gpu = "AMD R9700",
                                                  .where = "pause menu"});
    CHECK(url == "https://github.com/owner/repo/issues/new?template=bug.yml&details=" +
                     Encode("Build: v1.2\nOS: " + std::string(kOs) +
                            "\nRenderer: native\nGPU: AMD R9700\nReported from: pause menu\n"));
    const std::string bare = BugUrl("owner/repo", {});
    CHECK(Has(bare, Encode("Build: unknown\n")));
    CHECK(Has(bare, Encode("Renderer: unknown\n")));
    CHECK_FALSE(Has(bare, "GPU"));
}

TEST_CASE("what the player said goes into either form, ahead of the details") {
    const std::string bug = BugUrl("owner/repo", {.build = "b1", .renderer = "native", .where = "launcher"}, "No sound");
    CHECK(Has(bug, "template=bug.yml&what-happened=No%20sound&details=Build%3A%20b1"));
    const std::string crash = CrashUrl("owner/repo", {.report = "crash-1.txt", .build = "b1"}, "=== band3", "It closed");
    CHECK(Has(crash, "&what-happened=It%20closed&details=OS"));
    // a long one leaves room for the details, and the link stays short enough
    const std::string lengthy = BugUrl("owner/repo", {.build = "b1"}, std::string(20000, '!'));
    CHECK(lengthy.size() <= kMaxUrl);
    CHECK(Has(lengthy, "&details=Build%3A%20b1"));
}
