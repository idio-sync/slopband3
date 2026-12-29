#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_version.h"

// Setting the game up, apart from drawing it: which version a copy of the game
// needs once it's picked, and what the Game version screen offers. Pure.

namespace band3::launcher::ui {

// what a copy that's just been picked plays with
struct CopyChoice {
    std::string game_version;  // the setting's value
    // none of the versions added can be used with it: the player picks one next
    bool needs_version = false;
};
// `runs`: band3 can run the copy's own files. `now`: the setting as it is.
// `tu5` and `deluxe`: added, and whole. A copy that runs plays as it is; one
// that doesn't keeps the version chosen before, or takes one that's added.
CopyChoice ChoiceForCopy(bool runs, content::VersionChoice now, bool tu5, bool deluxe);

// what the Game version screen goes by
struct VersionFacts {
    struct Added {
        std::string build;    // Deluxe's "r1799"
        std::string problem;  // why it can't be used; empty when it can
    };
    std::optional<Added> tu5, deluxe;
    // the Deluxe kept from before the last one added
    std::optional<std::string> previous_deluxe;  // its build
    // what the copy's own files are, when band3 can run them
    std::optional<content::GameVersion> own;
    std::string own_build;
    // the version the game would start with, and whether it's the copy's own
    std::optional<content::GameVersion> in_use;
    bool in_use_is_own = false;
};

enum class VersionAction {
    kNone,  // a heading
    kUseTu5,
    kDownloadTu5,
    kAddTu5,
    kUseDeluxe,
    kAddDeluxe,
    kDeluxePage,
    kGoBackDeluxe,
    kUseOwn,
};
struct VersionRow {
    VersionAction action = VersionAction::kNone;
    std::string label;
    // a heading's: "In use", "Added"
    std::string status;
};
// the screen's rows: Title Update 5 first, then Deluxe, then the copy's own
// files when they run
std::vector<VersionRow> VersionRows(const VersionFacts& facts);

// a version by name, with its build: "Rock Band 3 Deluxe r1799"
std::string VersionText(content::GameVersion version, std::string_view build);
// the version in use, for the Settings row: "Title Update 5", "Rock Band 3
// Deluxe r1799 (your copy's own)", "None yet"
std::string InUseText(const VersionFacts& facts);

// whether picking it leads to playing Deluxe, so its notice shows first;
// `own`: what the copy's own files are
bool ShowsDeluxeNotice(VersionAction action, std::optional<content::GameVersion> own = std::nullopt);
// the notice's lines, under the title "Rock Band 3 Deluxe"
std::vector<std::string> DeluxeNotice();

inline constexpr std::string_view kDeluxePage = "https://github.com/hmxmilohax/rock-band-3-deluxe/releases";
inline constexpr std::string_view kDeluxeFile = "RB3DX-Xbox.zip";

// "12.3 of 17.3 MB"; just the size until anything's done
std::string ProgressText(int64_t done, int64_t total);

}
