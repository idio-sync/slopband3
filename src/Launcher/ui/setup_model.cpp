#include "setup_model.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace band3::launcher::ui {

using content::GameVersion;
using content::VersionChoice;

CopyChoice ChoiceForCopy(bool runs, VersionChoice now, bool tu5, bool deluxe) {
    if (runs) return {"auto"};
    if (now == VersionChoice::kDeluxe && deluxe) return {"deluxe"};
    if (tu5) return {"tu5"};
    if (deluxe) return {"deluxe"};
    return {"auto", true};
}

namespace {

// a version's heading: its build, and whether it's added or in use
std::string AddedStatus(const std::optional<VersionFacts::Added>& added, bool in_use) {
    if (!added) return "";
    if (!added->problem.empty()) return "Files missing";
    if (added->build.empty()) return in_use ? "In use" : "Added";
    return added->build + (in_use ? ", in use" : ", added");
}

}

std::vector<VersionRow> VersionRows(const VersionFacts& facts) {
    std::vector<VersionRow> rows;
    const auto version = [&](GameVersion v, const std::optional<VersionFacts::Added>& added, VersionAction use) {
        const bool in_use = facts.in_use == v && !facts.in_use_is_own;
        rows.push_back({VersionAction::kNone, content::VersionName(v), AddedStatus(added, in_use)});
        if (added && added->problem.empty() && !in_use) {
            rows.push_back({use, std::string("Use ") + content::VersionName(v)});
        }
    };
    constexpr const char* kOwnFiles = "I already have the files";
    constexpr const char* kDownloadPage = "Open the download page";
    version(GameVersion::kTu5, facts.tu5, VersionAction::kUseTu5);
    rows.push_back({VersionAction::kDownloadTu5,
                    std::string(facts.tu5 ? "Download again" : "Download") + (facts.disc_xex ? " (5 MB)" : " (17 MB)")});
    rows.push_back({VersionAction::kAddTu5, kOwnFiles});
    version(GameVersion::kDeluxe, facts.deluxe, VersionAction::kUseDeluxe);
    // its page first, until there's a Deluxe: that's where it comes from
    if (!facts.deluxe) rows.push_back({VersionAction::kDeluxePage, kDownloadPage});
    rows.push_back({VersionAction::kAddDeluxe, "Add the files I downloaded"});
    if (facts.previous_deluxe) {
        rows.push_back({VersionAction::kGoBackDeluxe,
                        "Go back to " + (facts.previous_deluxe->empty() ? "the one before" : *facts.previous_deluxe)});
    }
    if (facts.deluxe) rows.push_back({VersionAction::kDeluxePage, kDownloadPage});
    if (facts.own) {
        rows.push_back({VersionAction::kNone, "Your copy's own files",
                        VersionText(*facts.own, facts.own_build) + (facts.in_use_is_own ? ", in use" : "")});
        if (!facts.in_use_is_own) rows.push_back({VersionAction::kUseOwn, "Use the copy as it is"});
    }
    return rows;
}

std::string VersionText(GameVersion version, std::string_view build) {
    std::string text = content::VersionName(version);
    if (!build.empty()) text += " " + std::string(build);
    return text;
}

std::string InUseText(const VersionFacts& facts) {
    if (!facts.in_use) return "None yet";
    if (facts.in_use_is_own) return VersionText(*facts.in_use, facts.own_build) + " (your copy's own)";
    const auto& added = *facts.in_use == GameVersion::kTu5 ? facts.tu5 : facts.deluxe;
    return VersionText(*facts.in_use, added ? added->build : "");
}

bool ShowsDeluxeNotice(VersionAction action, std::optional<GameVersion> own) {
    switch (action) {
    case VersionAction::kUseDeluxe:
    case VersionAction::kAddDeluxe:
    case VersionAction::kDeluxePage:
    case VersionAction::kGoBackDeluxe: return true;
    case VersionAction::kUseOwn: return own == GameVersion::kDeluxe;
    default: return false;
    }
}

std::vector<std::string> DeluxeNotice() {
    return {"This project isn't affiliated with or endorsed by MiloHax, who make Rock Band 3 Deluxe.",
            "If you use Deluxe with this recomp, please don't go to them for help, support or bug reports. "
            "Report problems to this project instead."};
}

std::string DeluxeCommit(const VersionFacts& facts) {
    if (facts.deluxe) return facts.deluxe->commit;
    return facts.own == GameVersion::kDeluxe ? facts.own_commit : "";
}

std::string DeluxeAge(int days) {
    const auto count = [](int n, const char* what) {
        return std::to_string(n) + " " + what + (n == 1 ? "" : "s");
    };
    if (days < 1) return "less than a day";
    if (days < 21) return count(days, "day");
    if (days < 120) return count(days / 7, "week");
    if (days < 730) return count(int(days / 30.44), "month");
    return count(int(days / 365.25), "year");
}

std::string DeluxeCardText(const update::DeluxeNews& news) {
    std::string age = DeluxeAge(news.Days());
    if (age.front() == 'l') age.front() = 'L';
    return age + " out of date. The latest is r" + std::to_string(news.revision) + ".";
}

std::string DeluxeNewsText(const update::DeluxeNews& news) {
    const bool years = news.own_date.substr(0, 4) != news.date.substr(0, 4);
    // "2026-10-12" as "Oct 12", or "Oct 12, 2026" when the player's is from another year
    const auto day = [&](const std::string& date) {
        constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                           "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const int month = std::clamp(std::atoi(date.substr(5, 2).c_str()), 1, 12);
        return std::string(kMonths[month - 1]) + " " + std::to_string(std::atoi(date.substr(8, 2).c_str())) +
               (years ? ", " + date.substr(0, 4) : "");
    };
    return "Your Deluxe is " + DeluxeAge(news.Days()) + " out of date. The latest is r" +
           std::to_string(news.revision) + " from " + day(news.date) + ", with " + std::to_string(news.changes) +
           (news.changes == 1 ? " change" : " changes") + " since yours.";
}

std::string_view PlayWithName(PlayWith with) {
    switch (with) {
    case PlayWith::kFaceButtons: return "Face buttons";
    case PlayWith::kShoulders: return "Shoulder buttons";
    case PlayWith::kOwnButtons: return "My own buttons";
    case PlayWith::kKeyboard: return "Keyboard";
    }
    return "";
}

namespace {

using Frets = std::array<std::string_view, 5>;
constexpr Frets kFace{"a", "b", "y", "x", "lb"};
constexpr Frets kShoulder{"lb", "lt", "rb", "rt", "a"};

constexpr std::pair<std::string_view, std::string_view> kKeys[] = {
    {"keybind_a", "1,Space"},
    {"keybind_b", "2,Backspace"},
    {"keybind_y", "3"},
    {"keybind_x", "4"},
    {"keybind_left_shoulder", "5"},
    {"keybind_right_shoulder", "6"},
    {"keybind_dpad_up", "Up"},
    {"keybind_dpad_down", "Down"},
    // where the arrows were
    {"keybind_rstick_up", "Shift+Up"},
    {"keybind_rstick_down", "Shift+Down"},
};

PlayWith ButtonsNow(const SettingReader& settings) {
    const auto on = [&](const Frets& frets) {
        for (size_t f = 0; f < frets.size(); f++) {
            if (settings.value(kGamepadFrets[f]) != frets[f]) return false;
        }
        return true;
    };
    return on(kFace) ? PlayWith::kFaceButtons : on(kShoulder) ? PlayWith::kShoulders : PlayWith::kOwnButtons;
}

}

PlayWith PlayWithNow(const SettingReader& settings, bool gamepad) {
    if (settings.value("mnk_mode") == "true") return PlayWith::kKeyboard;
    const PlayWith buttons = ButtonsNow(settings);
    return buttons == PlayWith::kFaceButtons && !gamepad ? PlayWith::kKeyboard : buttons;
}

PlayWith PlayWithAtFirst(const SettingReader& settings, bool gamepad) {
    const PlayWith now = PlayWithNow(settings, gamepad);
    return now == PlayWith::kFaceButtons ? PlayWith::kShoulders : now;
}

std::vector<PlayWith> PlayWithChoices(const SettingReader& settings) {
    std::vector<PlayWith> out;
    if (ButtonsNow(settings) == PlayWith::kOwnButtons) out.push_back(PlayWith::kOwnButtons);
    out.insert(out.end(), {PlayWith::kShoulders, PlayWith::kFaceButtons, PlayWith::kKeyboard});
    return out;
}

std::vector<std::pair<std::string, std::string>> SettingsFor(PlayWith with, const SettingReader& settings) {
    std::vector<std::pair<std::string, std::string>> out{{"mnk_mode", with == PlayWith::kKeyboard ? "true" : "false"}};
    if (with == PlayWith::kFaceButtons || with == PlayWith::kShoulders) {
        const Frets& frets = with == PlayWith::kFaceButtons ? kFace : kShoulder;
        for (size_t f = 0; f < frets.size(); f++) out.emplace_back(kGamepadFrets[f], frets[f]);
    } else if (with == PlayWith::kKeyboard &&
               std::ranges::none_of(kKeys, [&](const auto& key) { return settings.changed(key.first); })) {
        for (const auto& [setting, keys] : kKeys) out.emplace_back(setting, keys);
    }
    return out;
}

std::string SizeText(uint64_t bytes) {
    if (bytes == 0) return "";
    char text[32];
    const double gb = double(bytes) / 1e9;
    if (gb >= 1) std::snprintf(text, sizeof(text), "%.1f GB", gb);
    else std::snprintf(text, sizeof(text), "%.0f MB", std::max(1.0, double(bytes) / 1e6));
    return text;
}

std::string SongsText(bool rb1, bool rb2, bool own_folder) {
    std::string text = "Rock Band 3";
    if (rb2) text += ", Rock Band 2";
    if (rb1) text += ", Rock Band 1";
    if (own_folder) text += ", your song folder";
    return text;
}

std::string ProgressText(int64_t done, int64_t total) {
    // rounded down, so it never says it's all there before it is
    const auto mb = [](int64_t bytes) {
        const int64_t tenths = std::max<int64_t>(0, bytes) / 100000;
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
    };
    if (total <= 0) return "";
    if (done <= 0) return mb(total) + " MB";
    return mb(done) + " of " + mb(std::max(total, done)) + " MB";
}

}
