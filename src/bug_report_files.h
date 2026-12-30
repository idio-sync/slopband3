#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "src/bug_report.h"

// A bug report's files: which of band3's runs have a log, and the zip made from
// one, its text cleaned (bug_report.h), in the logs folder. Nothing is sent.

namespace band3::bug_report {

// The runs whose logs are in `logs`: this one (`current_id`) first, then up to
// `count` earlier ones that started the game or crashed, the newest first. A
// run that only showed the launcher isn't one a player means.
std::vector<Run> ListRuns(const std::filesystem::path& logs, std::string_view current_id, size_t count);

// a log's text; of one longer than both, its first `head` bytes and last `tail`,
// in whole lines, with a line between saying what was left out
std::string ReadLog(const std::filesystem::path& log, size_t head = 1 << 20, size_t tail = 8 << 20);

struct Request {
    std::filesystem::path logs;
    // none: a report without a log
    std::optional<Run> run;
    // the player's own words, left as they are
    std::string what;
    // the build and the like, a line each
    std::string setup;
    // SettingsText's; empty leaves them out
    std::string settings;
    Known known;
};

struct Made {
    std::filesystem::path zip;
    // why there's no zip, a sentence
    std::string error;
    // the crash report, cleaned, for the issue
    std::string crash_text;
};
// writes logs/band3-report-<time>.zip and deletes all but the newest few
Made MakeReport(const Request& request);

}
