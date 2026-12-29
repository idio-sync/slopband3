// Checks setting the game up (src/Launcher/ui/setup_model.h): which version a
// picked copy plays with, and what the Game version screen offers.

#include <doctest/doctest.h>
#include <algorithm>
#include <ostream>
#include <string>
#include <vector>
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
    CHECK(Actions(facts) == A{VersionAction::kDownloadTu5, VersionAction::kAddTu5, VersionAction::kAddDeluxe,
                              VersionAction::kDeluxePage});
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

TEST_CASE("setup: progress in megabytes") {
    CHECK(ProgressText(0, 17'348'917) == "17.3 MB");
    CHECK(ProgressText(12'399'999, 17'348'917) == "12.3 of 17.3 MB");
    CHECK(ProgressText(0, 0) == "");
    CHECK(ProgressText(700'000'000, 1'258'565'387) == "700.0 of 1258.5 MB");
}
