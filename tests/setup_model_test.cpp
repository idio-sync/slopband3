// Checks setting the game up (src/Launcher/ui/setup_model.h): which version a
// picked copy plays with, and what the Game version screen offers.

#include <doctest/doctest.h>
#include <algorithm>
#include <map>
#include <ostream>
#include <set>
#include <string>
#include <vector>
#include "src/Launcher/key_names.h"
#include "src/Launcher/launcher_settings.h"
#include "src/Launcher/ui/setup_model.h"

using namespace band3::launcher::ui;
using band3::content::GameVersion;
using band3::content::VersionChoice;

namespace {

std::vector<VersionAction> Actions(const VersionFacts& facts) {
    std::vector<VersionAction> out;
    for (const VersionRow& r : VersionRows(facts)) {
        if (r.action != VersionAction::kNone) out.push_back(r.action);
    }
    return out;
}
using A = std::vector<VersionAction>;

std::string Status(const VersionFacts& facts, std::string_view heading) {
    for (const VersionRow& r : VersionRows(facts)) {
        if (r.action == VersionAction::kNone && r.label == heading) return r.status;
    }
    return "(no heading)";
}

}  // namespace

TEST_CASE("setup: a copy that runs plays as it is, whatever was chosen for the last one") {
    for (const VersionChoice now :
         {VersionChoice::kAuto, VersionChoice::kCopy, VersionChoice::kTu5, VersionChoice::kDeluxe}) {
        const CopyChoice c = ChoiceForCopy(true, now, true, true);
        CHECK(c.game_version == "auto");
        CHECK_FALSE(c.needs_version);
    }
}

TEST_CASE("setup: a disc copy keeps the version chosen, takes one that's added, or needs one") {
    CHECK(ChoiceForCopy(false, VersionChoice::kDeluxe, true, true).game_version == "deluxe");
    CHECK(ChoiceForCopy(false, VersionChoice::kTu5, true, true).game_version == "tu5");
    CHECK(ChoiceForCopy(false, VersionChoice::kAuto, true, true).game_version == "tu5");
    CHECK(ChoiceForCopy(false, VersionChoice::kCopy, false, true).game_version == "deluxe");
    // chosen, but gone or broken
    CHECK(ChoiceForCopy(false, VersionChoice::kDeluxe, true, false).game_version == "tu5");
    CHECK_FALSE(ChoiceForCopy(false, VersionChoice::kDeluxe, true, false).needs_version);
    const CopyChoice none = ChoiceForCopy(false, VersionChoice::kDeluxe, false, false);
    CHECK(none.needs_version);
    CHECK(none.game_version == "auto");
}

TEST_CASE("setup: with nothing added, Title Update 5's download is first and Deluxe has no download") {
    const VersionFacts facts;
    CHECK(Actions(facts) == A{VersionAction::kDownloadTu5, VersionAction::kAddTu5, VersionAction::kDeluxePage,
                              VersionAction::kAddDeluxe});
    CHECK(Status(facts, "Title Update 5") == "");
    CHECK(Status(facts, "Rock Band 3 Deluxe") == "");
    // neither is recommended over the other
    for (const VersionRow& r : VersionRows(facts)) {
        CHECK(r.label.find("ecommend") == std::string::npos);
        CHECK(r.status.find("ecommend") == std::string::npos);
    }
    CHECK(InUseText(facts) == "None yet");
}

TEST_CASE("setup: an added version can be used, unless it's the one in use or broken") {
    VersionFacts facts;
    facts.tu5 = VersionFacts::Added{};
    facts.deluxe = VersionFacts::Added{.build = "r1799"};
    facts.in_use = GameVersion::kTu5;
    CHECK(Actions(facts) == A{VersionAction::kDownloadTu5, VersionAction::kAddTu5, VersionAction::kUseDeluxe,
                              VersionAction::kAddDeluxe, VersionAction::kDeluxePage});
    CHECK(Status(facts, "Title Update 5") == "In use");
    CHECK(Status(facts, "Rock Band 3 Deluxe") == "r1799, added");
    CHECK(InUseText(facts) == "Title Update 5");

    facts.in_use = GameVersion::kDeluxe;
    facts.previous_deluxe = "r1790";
    CHECK(Actions(facts) == A{VersionAction::kUseTu5, VersionAction::kDownloadTu5, VersionAction::kAddTu5,
                              VersionAction::kAddDeluxe, VersionAction::kGoBackDeluxe, VersionAction::kDeluxePage});
    CHECK(Status(facts, "Rock Band 3 Deluxe") == "r1799, in use");
    CHECK(InUseText(facts) == "Rock Band 3 Deluxe r1799");

    facts.in_use = std::nullopt;
    facts.deluxe->problem = "Its default.xex is missing.";
    const A actions = Actions(facts);
    CHECK(std::ranges::find(actions, VersionAction::kUseDeluxe) == actions.end());
    CHECK(Status(facts, "Rock Band 3 Deluxe") == "Files missing");
}

TEST_CASE("setup: a copy with a version of its own offers that too") {
    VersionFacts facts;
    facts.tu5 = VersionFacts::Added{};
    facts.own = GameVersion::kDeluxe;
    facts.own_build = "r1736";
    facts.in_use = GameVersion::kTu5;
    A actions = Actions(facts);
    CHECK(actions.back() == VersionAction::kUseOwn);
    CHECK(Status(facts, "Your copy's own files") == "Rock Band 3 Deluxe r1736");
    // in use: nothing to pick, and the heading says so
    facts.in_use = GameVersion::kDeluxe;
    facts.in_use_is_own = true;
    actions = Actions(facts);
    CHECK(std::ranges::find(actions, VersionAction::kUseOwn) == actions.end());
    CHECK(actions.front() == VersionAction::kUseTu5);
    CHECK(Status(facts, "Your copy's own files") == "Rock Band 3 Deluxe r1736, in use");
    CHECK(Status(facts, "Rock Band 3 Deluxe") == "");
    CHECK(InUseText(facts) == "Rock Band 3 Deluxe r1736 (your copy's own)");
}

TEST_CASE("setup: Deluxe's notice shows on every way to it, and on none to Title Update 5") {
    for (const VersionAction a : {VersionAction::kUseDeluxe, VersionAction::kAddDeluxe, VersionAction::kDeluxePage,
                                  VersionAction::kGoBackDeluxe}) {
        CHECK(ShowsDeluxeNotice(a));
    }
    for (const VersionAction a : {VersionAction::kUseTu5, VersionAction::kDownloadTu5, VersionAction::kAddTu5}) {
        CHECK_FALSE(ShowsDeluxeNotice(a));
    }
    // the copy's own files, only when they're Deluxe's
    CHECK(ShowsDeluxeNotice(VersionAction::kUseOwn, GameVersion::kDeluxe));
    CHECK_FALSE(ShowsDeluxeNotice(VersionAction::kUseOwn, GameVersion::kTu5));
    std::string text;
    for (const std::string& line : DeluxeNotice()) text += line + " ";
    CHECK(text.find("isn't affiliated with or endorsed by MiloHax") != std::string::npos);
    CHECK(text.find("don't go to them") != std::string::npos);
    CHECK(text.find("this project") != std::string::npos);
}

namespace {

// settings as the launcher's model answers for them
struct Settings {
    std::map<std::string, std::string, std::less<>> defaults{
        {"mnk_mode", "false"},       {"gamepad_green", "a"},     {"gamepad_red", "b"},
        {"gamepad_yellow", "y"},     {"gamepad_blue", "x"},      {"gamepad_orange", "lb"},
        {"keybind_a", "Semicolon,Space"},                        {"keybind_b", "Quote,Backspace"},
        {"keybind_y", "P"},          {"keybind_x", "L"},         {"keybind_left_shoulder", "1"},
        {"keybind_right_shoulder", "3"},                         {"keybind_dpad_up", "Shift+Up"},
        {"keybind_dpad_down", "Shift+Down"},                     {"keybind_dpad_left", "Shift+Left"},
        {"keybind_dpad_right", "Shift+Right"},                   {"keybind_start", "X,Return"},
        {"keybind_back", "Z,Tab"},   {"keybind_left_trigger", "Q,I"},
        {"keybind_right_trigger", "E,O"},                        {"keybind_lstick_up", "W"},
        {"keybind_lstick_down", "S"},                            {"keybind_lstick_left", "A"},
        {"keybind_lstick_right", "D"},                           {"keybind_lstick_press", "F"},
        {"keybind_rstick_up", "Up"}, {"keybind_rstick_down", "Down"},
        {"keybind_rstick_left", "Left"},                         {"keybind_rstick_right", "Right"},
        {"keybind_rstick_press", "K"}};
    std::map<std::string, std::string, std::less<>> values = defaults;

    SettingReader Reader() const {
        return {.value = [this](std::string_view s) { return values.find(s)->second; },
                .changed = [this](std::string_view s) { return values.find(s)->second != defaults.find(s)->second; }};
    }
    void Apply(PlayWith with) {
        for (const auto& [setting, value] : SettingsFor(with, Reader())) {
            REQUIRE(values.contains(setting));
            values[setting] = value;
        }
    }
};

}  // namespace

TEST_CASE("setup: the download's size goes by the copy") {
    const auto label = [](const VersionFacts& facts) {
        for (const VersionRow& r : VersionRows(facts)) {
            if (r.action == VersionAction::kDownloadTu5) return r.label;
        }
        return std::string();
    };
    VersionFacts facts;
    CHECK(label(facts) == "Download (17 MB)");
    facts.disc_xex = true;
    CHECK(label(facts) == "Download (5 MB)");
    facts.tu5 = VersionFacts::Added{};
    CHECK(label(facts) == "Download again (5 MB)");
}

TEST_CASE("setup: what's played with is read back as it was chosen") {
    for (const PlayWith with : {PlayWith::kFaceButtons, PlayWith::kShoulders, PlayWith::kKeyboard}) {
        Settings s;
        s.Apply(with);
        CHECK(PlayWithNow(s.Reader(), true) == with);
        // and any other can be chosen after it
        for (const PlayWith next : {PlayWith::kFaceButtons, PlayWith::kShoulders, PlayWith::kKeyboard}) {
            Settings again = s;
            again.Apply(next);
            CHECK(PlayWithNow(again.Reader(), true) == next);
        }
    }
    // nothing chosen yet: the keyboard only without a gamepad
    CHECK(PlayWithNow(Settings{}.Reader(), true) == PlayWith::kFaceButtons);
    CHECK(PlayWithNow(Settings{}.Reader(), false) == PlayWith::kKeyboard);
}

TEST_CASE("setup: the shoulder buttons are marked as it first asks") {
    using enum PlayWith;
    CHECK(PlayWithAtFirst(Settings{}.Reader(), true) == kShoulders);
    CHECK(PlayWithAtFirst(Settings{}.Reader(), false) == kKeyboard);
    // buttons the player has set already stay marked
    Settings own;
    own.values["gamepad_green"] = "rt";
    CHECK(PlayWithAtFirst(own.Reader(), true) == kOwnButtons);
    Settings keyboard;
    keyboard.Apply(kKeyboard);
    CHECK(PlayWithAtFirst(keyboard.Reader(), true) == kKeyboard);
}

TEST_CASE("setup: a player's own buttons are offered, and kept") {
    Settings s;
    CHECK(PlayWithChoices(s.Reader()) ==
          std::vector<PlayWith>{PlayWith::kShoulders, PlayWith::kFaceButtons, PlayWith::kKeyboard});
    s.values["gamepad_green"] = "rt";
    CHECK(PlayWithChoices(s.Reader()).front() == PlayWith::kOwnButtons);
    CHECK(PlayWithNow(s.Reader(), false) == PlayWith::kOwnButtons);
    s.Apply(PlayWith::kOwnButtons);
    CHECK(s.values["gamepad_green"] == "rt");
}

TEST_CASE("setup: the keyboard's keys can fret and strum at once, each key doing one thing") {
    using band3::launcher::ParseKeyChord;
    using band3::launcher::SdkKeyCode;
    using band3::launcher::SplitKeyList;
    Settings s;
    s.Apply(PlayWith::kKeyboard);
    CHECK(s.values["mnk_mode"] == "true");
    // no modifier on a fret or a strum: holding one lets go of the other
    for (const char* setting : {"keybind_a", "keybind_b", "keybind_y", "keybind_x", "keybind_left_shoulder",
                                "keybind_dpad_up", "keybind_dpad_down"}) {
        for (const std::string& chord : SplitKeyList(s.values[setting])) {
            CHECK_MESSAGE(ParseKeyChord(chord).mods == 0, setting);
            CHECK_MESSAGE(SdkKeyCode(ParseKeyChord(chord).key) != 0, setting);
        }
    }
    std::set<std::pair<int, int>> used;
    for (const auto& [setting, keys] : s.values) {
        if (!setting.starts_with("keybind_")) continue;
        for (const std::string& chord : SplitKeyList(keys)) {
            const auto key = ParseKeyChord(chord);
            CHECK_MESSAGE(used.insert({key.mods, SdkKeyCode(key.key)}).second, setting);
        }
    }
    // keys the player has set aren't touched
    Settings own;
    own.values["keybind_y"] = "J";
    own.Apply(PlayWith::kKeyboard);
    CHECK(own.values["keybind_y"] == "J");
    CHECK(own.values["keybind_a"] == "Semicolon,Space");
    CHECK(own.values["mnk_mode"] == "true");
}

TEST_CASE("setup: every setting the controls step writes is one the launcher has") {
    for (const PlayWith with : {PlayWith::kFaceButtons, PlayWith::kShoulders, PlayWith::kKeyboard}) {
        for (const auto& [setting, value] : SettingsFor(with, Settings{}.Reader())) {
            const auto table = band3::launcher::SettingTable();
            const auto it = std::ranges::find(table, setting, &band3::launcher::Setting::cvar);
            REQUIRE_MESSAGE(it != table.end(), setting);
            if (!setting.starts_with("gamepad_")) continue;
            CHECK_MESSAGE(std::ranges::find(it->choices, value, &band3::launcher::Choice::value) != it->choices.end(),
                          setting);
        }
    }
}

TEST_CASE("setup: progress in megabytes") {
    CHECK(ProgressText(0, 17'348'917) == "17.3 MB");
    CHECK(ProgressText(12'399'999, 17'348'917) == "12.3 of 17.3 MB");
    CHECK(ProgressText(0, 0) == "");
    CHECK(ProgressText(700'000'000, 1'258'565'387) == "700.0 of 1258.5 MB");
}

TEST_CASE("setup: a size and the song list read as a player would say them") {
    CHECK(SizeText(0) == "");
    CHECK(SizeText(1) == "1 MB");
    CHECK(SizeText(17'300'000) == "17 MB");
    CHECK(SizeText(7'300'000'000) == "7.3 GB");
    CHECK(SongsText(false, false, false) == "Rock Band 3");
    CHECK(SongsText(true, true, false) == "Rock Band 3, Rock Band 2, Rock Band 1");
    CHECK(SongsText(false, false, true) == "Rock Band 3, your song folder");
}
