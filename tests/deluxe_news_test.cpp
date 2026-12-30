// Checks reading GitHub's word on how far behind a Rock Band 3 Deluxe is
// (src/Net/deluxe_news.cpp), and how the launcher puts it.

#include <doctest/doctest.h>
#include <string>
#include "src/Launcher/ui/setup_model.h"
#include "src/Net/deluxe_news.h"

using namespace band3::update;
using band3::launcher::ui::DeluxeAge;
using band3::launcher::ui::DeluxeCardText;
using band3::launcher::ui::DeluxeNewsText;

namespace {

constexpr const char* kLatest = "58a1a7de8bcf24a89d9bf13f3189db25709cdb1f";

// GitHub's comparison, cut down to what's read
std::string Compare(const std::string& status, const std::string& own, const std::string& latest, int behind) {
    const auto commit = [](const std::string& date) {
        return R"({"commit": {"author": {"date": ")" + date + R"("}, "committer": {"date": "2000-01-01T00:00:00Z"}}})";
    };
    return R"({"status": ")" + status + R"(", "ahead_by": 0, "behind_by": )" + std::to_string(behind) +
           R"(, "base_commit": )" + commit(latest) + R"(, "merge_base_commit": )" + commit(own) + "}";
}

}

TEST_CASE("Deluxe news: a build's number is the days since its first commit") {
    // r1799 and r1736 as their version files have them
    CHECK(DeluxeRevision(*SecondsOf("2026-12-14T04:52:57Z")) == 1799);
    CHECK(DeluxeRevision(*SecondsOf("2026-10-12T15:15:42Z")) == 1736);
    CHECK(SecondsOf("1970-01-02T00:00:01Z") == 86401);
    CHECK_FALSE(SecondsOf("2026-13-14T04:52:57Z"));
    CHECK_FALSE(SecondsOf("2026-02-30T04:52:57Z"));
    CHECK_FALSE(SecondsOf("2026-12-14"));
    CHECK_FALSE(SecondsOf("2026-12-14T04:52:57+01"));
    CHECK_FALSE(SecondsOf(""));
}

TEST_CASE("Deluxe news: the latest is the last build's commit") {
    CHECK(ParseLatestDeluxe(R"({"total_count": 476, "workflow_runs": [{"head_sha": ")" + std::string(kLatest) +
                            R"("}]})") == kLatest);
    CHECK_FALSE(ParseLatestDeluxe(R"({"total_count": 0, "workflow_runs": []})"));
    // never anything else in the next address
    CHECK_FALSE(ParseLatestDeluxe(R"({"workflow_runs": [{"head_sha": "../../../elsewhere"}]})"));
    CHECK_FALSE(ParseLatestDeluxe(R"({"message": "Not Found"})"));
    CHECK_FALSE(ParseLatestDeluxe("not json"));
}

TEST_CASE("Deluxe news: how far behind") {
    CHECK(CompareDeluxePath("228fb43", "58a1a7de") == "/compare/58a1a7de...228fb43?page=2&per_page=1");
    const auto answer =
        ParseDeluxeCompare(200, Compare("behind", "2026-10-12T15:15:42Z", "2026-12-29T20:17:49Z", 181));
    CHECK(answer.known);
    REQUIRE(answer.news);
    CHECK(answer.news->own_revision == 1736);
    CHECK(answer.news->own_date == "2026-10-12");
    CHECK(answer.news->revision == 1815);
    CHECK(answer.news->date == "2026-12-29");
    CHECK(answer.news->changes == 181);
    CHECK(answer.news->Days() == 79);
}

TEST_CASE("Deluxe news: none for the latest, one past it, or someone's own") {
    for (const char* status : {"identical", "ahead", "diverged"}) {
        const auto answer =
            ParseDeluxeCompare(200, Compare(status, "2026-12-29T20:17:49Z", "2026-12-29T20:17:49Z", 0));
        CHECK(answer.known);
        CHECK_FALSE(answer.news);
    }
    CHECK(ParseDeluxeCompare(404, R"({"message": "Not Found"})").known);
    CHECK_FALSE(ParseDeluxeCompare(404, R"({"message": "Not Found"})").news);
}

TEST_CASE("Deluxe news: no answer isn't an up-to-date one") {
    CHECK_FALSE(ParseDeluxeCompare(0, "").known);
    CHECK_FALSE(ParseDeluxeCompare(403, R"({"message": "API rate limit exceeded"})").known);
    CHECK_FALSE(ParseDeluxeCompare(200, "not json").known);
    CHECK_FALSE(ParseDeluxeCompare(200, R"({"status": "sideways"})").known);
    CHECK_FALSE(ParseDeluxeCompare(200, Compare("behind", "", "2026-12-29T20:17:49Z", 3)).known);
}

TEST_CASE("Deluxe news: the age reads as a player would say it") {
    CHECK(DeluxeAge(0) == "less than a day");
    CHECK(DeluxeAge(1) == "1 day");
    CHECK(DeluxeAge(20) == "20 days");
    CHECK(DeluxeAge(21) == "3 weeks");
    CHECK(DeluxeAge(79) == "11 weeks");
    CHECK(DeluxeAge(119) == "17 weeks");
    CHECK(DeluxeAge(120) == "3 months");
    CHECK(DeluxeAge(400) == "13 months");
    CHECK(DeluxeAge(800) == "2 years");
}

TEST_CASE("Deluxe news: the card's line and the Game version screen's") {
    DeluxeNews news{.own_revision = 1736, .own_date = "2026-10-12", .revision = 1815, .date = "2026-12-29",
                    .changes = 181};
    CHECK(DeluxeCardText(news) == "11 weeks out of date. The latest is r1815.");
    CHECK(DeluxeNewsText(news) ==
          "Your Deluxe is 11 weeks out of date. The latest is r1815 from Dec 29, with 181 changes since yours.");
    news.own_revision = news.revision;
    CHECK(DeluxeCardText(news) == "Less than a day out of date. The latest is r1815.");
    // the year when the player's is from another one
    news = {.own_revision = 1814, .own_date = "2026-12-29", .revision = 1822, .date = "2027-01-05", .changes = 1};
    CHECK(DeluxeNewsText(news) ==
          "Your Deluxe is 8 days out of date. The latest is r1822 from Jan 5, 2027, with 1 change since yours.");
}
