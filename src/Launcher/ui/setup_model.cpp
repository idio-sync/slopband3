#include "setup_model.h"
#include <algorithm>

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
    constexpr const char* kOwnFiles = "Use a .zip or folder I have";
    version(GameVersion::kTu5, facts.tu5, VersionAction::kUseTu5);
    rows.push_back({VersionAction::kDownloadTu5, facts.tu5 ? "Download again (17 MB)" : "Download (17 MB)"});
    rows.push_back({VersionAction::kAddTu5, kOwnFiles});
    version(GameVersion::kDeluxe, facts.deluxe, VersionAction::kUseDeluxe);
    rows.push_back({VersionAction::kAddDeluxe, kOwnFiles});
    if (facts.previous_deluxe) {
        rows.push_back({VersionAction::kGoBackDeluxe,
                        "Go back to " + (facts.previous_deluxe->empty() ? "the one before" : *facts.previous_deluxe)});
    }
    rows.push_back({VersionAction::kDeluxePage, "Open Deluxe's download page"});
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
