#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "src/bug_report.h"

// A bug report's files: which of band3's runs have a log, and the zip made from
// one, its text cleaned (bug_report.h): in the logs folder, for the player to
// attach to a public issue, or in memory, for band3's server.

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

    // The rest is only for band3's server, whose reports are private: a public
    // one never has the contact or the dump.
    std::string contact;
    // the run's crash dump too, which can't be cleaned
    bool dump = false;
    // `setup`, apart
    Info info;
};

// the crash dump beside a run's crash report; empty without one
std::filesystem::path DumpOf(const Run& run);

struct Made {
    std::filesystem::path zip;
    // why there's no zip, a sentence
    std::string error;
    // the crash report, cleaned, for the issue
    std::string crash_text;
};
// writes logs/band3-report-<time>.zip and deletes all but the newest few
Made MakeReport(const Request& request);

// the most band3's server takes: its internal/reports/report.go has it too
inline constexpr size_t kMaxSent = 2'000'000;

struct Packed {
    std::string zip;
    // why there's none, a sentence
    std::string error;
    // what was left out to fit, a sentence; "" when nothing was
    std::string left_out;
};
// a report for band3's server: over `limit`, first without its dump, then with
// less of its log
Packed PackReport(const Request& request, size_t limit = kMaxSent);
// the same as logs/report-preview.zip, for the player to look through
Made MakePreview(const Request& request);

}
