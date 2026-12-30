#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Reading what GitHub says of Rock Band 3 Deluxe's builds (deluxe_check.h),
// apart from asking for it. Pure.
//
// Deluxe's repository builds every push to its develop branch and puts the
// zips on one rolling release, whose tag never moves: the last build that
// succeeded says which commit the zips are of. A build's version file has its
// commit ("r1799+228fb43"), and its number is the days from the project's
// first commit to that one (dependencies/python/gen_version.py), so two
// numbers are as far apart as the builds are in days.

namespace band3::update {

// a Deluxe that's newer than the one asked about
struct DeluxeNews {
    // their numbers and the dates of their commits (UTC): 1799, "2026-12-14"
    int own_revision = 0;
    std::string own_date;
    int revision = 0;
    std::string date;
    // the commits between them
    int changes = 0;

    int Days() const { return revision - own_revision; }
};

// "2026-12-14T04:52:57Z" as seconds since 1970; nullopt for anything else
std::optional<int64_t> SecondsOf(std::string_view iso_time);
// the number of a Deluxe built from a commit made then
int DeluxeRevision(int64_t seconds);

// the last build that succeeded, after the repository's API address
std::string LatestDeluxePath();
// the commit it was built from, out of GitHub's reply
std::optional<std::string> ParseLatestDeluxe(std::string_view json);

// The two compared, latest first: the reply then has both commits and none of
// the changes between them, a few KiB however far apart they are.
std::string CompareDeluxePath(std::string_view own, std::string_view latest);

struct DeluxeAnswer {
    // GitHub answered: false is worth a line in the log
    bool known = false;
    // empty when `own` is the latest, is past it, or isn't one of the
    // repository's (built by someone else)
    std::optional<DeluxeNews> news;
};
// GitHub's reply to CompareDeluxePath: its HTTP status (0 for none) and body
DeluxeAnswer ParseDeluxeCompare(int status, std::string_view json);

}
