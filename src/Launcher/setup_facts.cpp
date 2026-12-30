#include "setup_facts.h"
#include <system_error>
#include "game_data_check.h"
#include "src/Content/tu5_xex.h"
#include "src/Content/version_install.h"

namespace band3::launcher {

namespace fs = std::filesystem;
using content::GameVersion;

namespace {

bool Whole(const fs::path& versions_folder, GameVersion version) {
    const auto added = content::FindAdded(versions_folder, version);
    return added && added->problem.empty();
}

PickedCopy Look(const fs::path& picked, const content::VersionSettings& now, bool follow) {
    PickedCopy out{.path = picked};
    out.own = content::VersionOf(content::OpenGameCopy(picked).files);
    out.choice = ui::ChoiceForCopy(out.own.has_value(), now.choice, Whole(now.folder, GameVersion::kTu5),
                                   Whole(now.folder, GameVersion::kDeluxe));
    // as it would play with that
    const GameDataCheck check =
        CheckGameData(picked, {now.folder, content::VersionChoiceFrom(out.choice.game_version)});
    if (check.ok || (check.problem == GameDataProblem::kXexWrongVersion && out.choice.needs_version)) return out;
    if (follow && (check.problem == GameDataProblem::kGameInSubfolder ||
                   check.problem == GameDataProblem::kDiscImageInside)) {
        return Look(check.nested, now, false);
    }
    std::error_code ec;
    if (check.problem == GameDataProblem::kFolderMissing && fs::exists(picked, ec)) {
        out.problem = "That file isn't a disc image (.iso) or a Games on Demand copy band3 can read.";
    } else {
        out.problem = DescribeCheck(check);
    }
    return out;
}

}

PickedCopy LookAtCopy(const fs::path& picked, const content::VersionSettings& now) { return Look(picked, now, true); }

ui::VersionFacts ReadVersionFacts(const fs::path& root, const content::VersionSettings& settings) {
    ui::VersionFacts out;
    const auto added = [&](GameVersion version) -> std::optional<ui::VersionFacts::Added> {
        const auto found = content::FindAdded(settings.folder, version);
        if (!found) return std::nullopt;
        ui::VersionFacts::Added out{.build = content::ReadVersionNote(found->folder).build,
                                    .problem = found->problem};
        if (version == GameVersion::kDeluxe) {
            if (auto build = content::DeluxeBuildIn(content::FolderSource(found->folder))) out.commit = build->commit;
        }
        return out;
    };
    out.tu5 = added(GameVersion::kTu5);
    out.deluxe = added(GameVersion::kDeluxe);
    if (const auto previous = content::PreviousDeluxe(settings.folder)) {
        out.previous_deluxe = content::ReadVersionNote(previous->folder).build;
    }
    const content::Game game = content::OpenGame(root, settings);
    out.own = content::VersionOf(game.copy.files);
    out.disc_xex = content::HasDiscXex(*game.copy.files);
    if (out.own == GameVersion::kDeluxe) {
        const auto build = content::DeluxeBuildIn(game.copy.files).value_or(content::DeluxeBuild{});
        out.own_build = build.version;
        out.own_commit = build.commit;
    }
    if (game.added) {
        out.in_use = game.added->version;
    } else if (!game.missing) {
        out.in_use = out.own;
        out.in_use_is_own = out.own.has_value();
    }
    return out;
}

}
