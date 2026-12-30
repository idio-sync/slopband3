#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "src/crash_report.h"

// What a bug report says, and the player's details taken out of it before it
// leaves their PC: their account's folder, profile names, Xbox IDs, network and
// hardware addresses, email addresses, and what their private settings hold.
// Text in, text out, so the unit tests can check it; bug_report_files.h reads
// and writes the files.

namespace band3::bug_report {

// Lines every log has, by which a report tells runs apart: the run's ID
// (crash_trace::RunId, which its crash report is named by too), and that the
// game was started, not only the launcher.
inline constexpr std::string_view kRunLine = "band3 run ";
inline constexpr std::string_view kGameLine = "The game starts";

// details known without reading them in the log
struct Known {
    std::vector<std::string> names;  // profiles'
    std::vector<std::string> xuids;  // 16 hex digits
    // private settings by name, with what they're set to
    std::vector<std::pair<std::string, std::string>> secrets;
};

// Takes the details out. One for all of a report's files, so a value has the
// same stand-in ("<ip-2>") in each and what a log tells can still be followed.
class Cleaner {
public:
    explicit Cleaner(Known known);
    // the names and Xbox IDs a log gives for profiles, to look for everywhere
    void Learn(std::string_view text);
    std::string Clean(std::string_view text);

private:
    std::string StandIn(const char* kind, const std::string& value);
    std::string CleanLine(std::string_view line);

    std::vector<std::string> names_;
    std::vector<std::string> xuids_;
    std::vector<std::pair<std::string, std::string>> secrets_;
    std::map<std::pair<std::string, std::string>, std::string> stand_ins_;
    std::map<std::string, int> counts_;
};

// a text setting whose value a report leaves out: passwords, tokens and
// accounts. Goes by the name too, so a new one is private without being listed.
bool PrivateSetting(std::string_view name);

struct SettingValue {
    std::string name, value, default_value;
};
// the settings that aren't at their defaults, a line each, by name; "(set)" for
// a private one
std::string SettingsText(std::vector<SettingValue> settings);

// one of band3's runs, as its log tells it
struct Run {
    std::filesystem::path log;
    // the crash report it left, if it did
    std::filesystem::path crash;
    std::string id;
    std::string build;
    // local times, "2026-12-30 10:24:32"
    std::string started, ended;
    // got as far as starting the game
    bool game = false;
    // the one asking
    bool current = false;
};
// "Today at 10:24, for 38 minutes, crashed"; `today`: "2026-12-30"
std::string DescribeRun(const Run& run, std::string_view today);

enum class Opened { kInGame, kLauncher };
// The run a report is about until the player picks another: the one that crashed
// (`crash_id`, from the crash notice), this one from in game, and from the
// launcher the last one that played, since this one hasn't yet.
int DefaultRun(const std::vector<Run>& runs, Opened from, std::string_view crash_id);

// what ended the run a crash report is from, by its text
crash_report::Kind KindOf(std::string_view report);

// the same, finer, as a word: "access-violation", "sigsegv", "gpu-hang"
std::string CrashWord(std::string_view report);
// What tells a crash from others wherever it happened: its word and the first
// three functions of the game's, band3's or the SDK's in its last trace,
// "access-violation:82803F00:F19C2D07:82270080". A function of the game's is
// its address. Another is F and a hash of its module, where in it the crash was
// and how long it is, which stay the same in the next build unless its code
// changes. "" with fewer than two, and for a GPU hang: they all end in the same
// place, whatever hung.
std::string Signature(std::string_view report);

// report.json, which band3's server reads (band3-rooms' internal/reports)
struct Info {
    // 32 hex digits, the same each time one report is sent
    std::string id;
    std::string what, contact;
    std::string build, os, renderer, gpu, from, run;
    // a crash's
    std::string crash, signature;
};
std::string InfoJson(const Info& info);
// a new Info::id
std::string NewId();

}
