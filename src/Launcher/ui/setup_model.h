#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "src/Content/game_version.h"
#include "src/Net/deluxe_news.h"

// Setting the game up, apart from drawing it: which version a copy of the game
// needs once it's picked, what the Game version screen offers, and what the
// player plays with when no instrument is plugged in. Pure.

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
        std::string commit{};  // Deluxe's, to look for a newer one by
    };
    std::optional<Added> tu5, deluxe;
    // the Deluxe kept from before the last one added
    std::optional<std::string> previous_deluxe;  // its build
    // what the copy's own files are, when band3 can run them
    std::optional<content::GameVersion> own;
    std::string own_build;
    std::string own_commit;
    // the copy has the original disc's default.xex: the smaller download will do
    bool disc_xex = false;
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

// the Deluxe there is, added or the copy's own, by its commit; "" for none
std::string DeluxeCommit(const VersionFacts& facts);
// from this many days behind, a newer Deluxe is shown in a colour: it has a new
// build most weeks, so one that's a little behind is as it should be
inline constexpr int kDeluxeOldDays = 30;
// how far apart two Deluxes are: "15 days", "11 weeks", "5 months"
std::string DeluxeAge(int days);
// a newer one on the hub's card, under the version: "11 weeks out of date. The
// latest is r1815."
std::string DeluxeCardText(const update::DeluxeNews& news);
// and on the Game version screen: "Your Deluxe is 11 weeks out of date. The
// latest is r1815 from Dec 29, with 181 changes since yours."
std::string DeluxeNewsText(const update::DeluxeNews& news);

// a file's size: "7.3 GB"; "" when it's not known
std::string SizeText(uint64_t bytes);
// what's in the song list: "Rock Band 3", "Rock Band 3, Rock Band 2, your song folder"
std::string SongsText(bool rb1, bool rb2, bool own_folder);

// "12.3 of 17.3 MB"; just the size until anything's done
std::string ProgressText(int64_t done, int64_t total);

// what a player without an instrument plays guitar with
enum class PlayWith {
    kFaceButtons,  // a gamepad, its frets as an Xbox 360 guitar reports them
    kShoulders,    // a gamepad, its frets on the bumpers and triggers
    kOwnButtons,   // a gamepad, its frets as the player already put them
    kKeyboard,
};
std::string_view PlayWithName(PlayWith with);

// a setting's value now, and whether it's not its default
struct SettingReader {
    std::function<std::string(std::string_view)> value;
    std::function<bool(std::string_view)> changed;
};
// what the settings say now; with nothing chosen yet, the keyboard when
// there's no gamepad
PlayWith PlayWithNow(const SettingReader& settings, bool gamepad);
// what's marked as setup first asks: as above, but a gamepad's shoulder buttons
// where its buttons are still the defaults
PlayWith PlayWithAtFirst(const SettingReader& settings, bool gamepad);
// the ways offered: the player's own buttons only when they have some
std::vector<PlayWith> PlayWithChoices(const SettingReader& settings);
// The settings `with` plays by, as (setting, value). The keyboard gets keys that
// can be played: as the SDK has them a strum is Shift and an arrow, and a fret's
// key doesn't count while Shift is held. Keys the player has set stay theirs.
std::vector<std::pair<std::string, std::string>> SettingsFor(PlayWith with, const SettingReader& settings);

// the settings each fret is on, green first: a gamepad's, or the keyboard's
inline constexpr std::array<std::string_view, 5> kGamepadFrets{"gamepad_green", "gamepad_red", "gamepad_yellow",
                                                               "gamepad_blue", "gamepad_orange"};
inline constexpr std::array<std::string_view, 5> kKeyboardFrets{"keybind_a", "keybind_b", "keybind_y", "keybind_x",
                                                                "keybind_left_shoulder"};

}
