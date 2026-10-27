// Checks reading which commit a build is and which nightly GitHub says is the
// latest (src/Net/update_release.cpp), for the update check.

#include <doctest/doctest.h>
#include <string>
#include "src/Net/update_release.h"

using namespace band3::update;

namespace {

// GitHub's releases/latest reply, cut down to what's read
std::string Reply(std::string_view tag, std::string_view asset, bool draft = false,
                  std::string_view page = "https://github.com/owner/band3/releases/tag/") {
    return R"({"tag_name": ")" + std::string(tag) + R"(", "draft": )" + (draft ? "true" : "false") +
           R"(, "html_url": ")" + std::string(page) + std::string(tag) + R"(", "assets": [)" +
           R"({"name": "slopband3-abc1234-linux-amd64-release.zip"}, {"name": ")" + std::string(asset) +
           R"("}]})";
}

}

TEST_CASE("a build tag names the commit it was built from") {
    // commits past the last nightly: describe's -g hash, not the nightly's
    CHECK(CommitOfBuildTag("nightly-20261026-41aca43-4-g7f1604712") == "7f1604712");
    // past the old rolling tag
    CHECK(CommitOfBuildTag("nightly-12-g7f1604712") == "7f1604712");
    // exactly a nightly
    CHECK(CommitOfBuildTag("nightly-20261026-41aca43") == "41aca43");
    // describe --always, with no tags fetched
    CHECK(CommitOfBuildTag("7f1604712") == "7f1604712");
    CHECK_FALSE(CommitOfBuildTag("nightly-20261026-41aca43-4-g7f1604712-dirty"));
    CHECK_FALSE(CommitOfBuildTag("unknown"));
    CHECK_FALSE(CommitOfBuildTag(""));
    CHECK_FALSE(CommitOfBuildTag("v1.0"));
}

TEST_CASE("the card shows a build by its commit, as the nightlies name it") {
    CHECK(ShownVersion("nightly-20261026-41aca43-4-g7f1604712") == "7f16047");
    CHECK(ShownVersion("nightly-20261026-41aca43") == "41aca43");
    CHECK(ShownVersion("nightly-20261026-41aca43-4-g7f1604712-dirty") == "7f16047-dirty");
    CHECK(ShownVersion("7f1604712") == "7f16047");
    CHECK(ShownVersion("unknown") == "unknown");
    CHECK(ShownVersion("v1.0") == "v1.0");
}

TEST_CASE("the latest nightly is read when it has this build's zip") {
    const auto r = ParseLatest(Reply("nightly-20261025-def5678", "slopband3-def5678-win-amd64-release.zip"),
                               "win-amd64-release");
    REQUIRE(r);
    CHECK(r->tag == "nightly-20261025-def5678");
    CHECK(r->date == "2026-10-25");
    CHECK(r->commit == "def5678");
    CHECK(r->page == "https://github.com/owner/band3/releases/tag/nightly-20261025-def5678");
}

TEST_CASE("a release that isn't a nightly for this build is none") {
    const std::string zip = "slopband3-def5678-win-amd64-release.zip";
    // no zip for this build (only another commit's Linux one)
    CHECK_FALSE(ParseLatest(Reply("nightly-20261025-def5678", "notes.txt"), "win-amd64-release"));
    // a zip of another commit's
    CHECK_FALSE(ParseLatest(Reply("nightly-20261025-def5678", "slopband3-0000000-win-amd64-release.zip"),
                            "win-amd64-release"));
    CHECK_FALSE(ParseLatest(Reply("nightly-20261025-def5678", zip, true), "win-amd64-release"));
    CHECK_FALSE(ParseLatest(Reply("nightly", zip), "win-amd64-release"));
    CHECK_FALSE(ParseLatest(Reply("v1.0", zip), "win-amd64-release"));
    CHECK_FALSE(ParseLatest(Reply("nightly-2026105-def5678", zip), "win-amd64-release"));
    // a page that isn't GitHub's is never opened
    CHECK_FALSE(ParseLatest(Reply("nightly-20261025-def5678", zip, false, "https://example.com/"),
                            "win-amd64-release"));
    CHECK_FALSE(ParseLatest("not json", "win-amd64-release"));
    CHECK_FALSE(ParseLatest(R"({"message": "Not Found"})", "win-amd64-release"));
}

TEST_CASE("a nightly is newer only when GitHub says it's ahead of this build") {
    CHECK(ComparePath("be61a87b0", "41aca43") == "/compare/be61a87b0...41aca43?page=2&per_page=1");
    const auto order = [](std::string_view status) {
        return ParseCompare(200, R"({"status": ")" + std::string(status) + R"(", "ahead_by": 3})");
    };
    CHECK(order("ahead") == Order::kNewer);
    // this build is past the latest nightly, a local one past main's
    CHECK(order("behind") == Order::kNotNewer);
    CHECK(order("identical") == Order::kNotNewer);
    CHECK(order("diverged") == Order::kNotNewer);
    // a commit GitHub doesn't have: never offered one
    CHECK(ParseCompare(404, R"({"message": "Not Found"})") == Order::kNotNewer);
    // no answer: can't say
    CHECK(order("sideways") == Order::kUnknown);
    CHECK(ParseCompare(200, "not json") == Order::kUnknown);
    CHECK(ParseCompare(403, R"({"message": "API rate limit exceeded"})") == Order::kUnknown);
    CHECK(ParseCompare(0, "") == Order::kUnknown);
}

TEST_CASE("another build is told by as many digits as both commits have") {
    CHECK_FALSE(IsOther("7f1604712", "7f16047"));
    CHECK_FALSE(IsOther("7f16047", "7f1604712"));
    CHECK(IsOther("7f1604712", "41aca43"));
    CHECK(IsOther("", "41aca43"));
}
