#pragma once
#include <filesystem>
#include <optional>
#include <string>

#include "src/Content/game_version.h"
#include "ui/setup_model.h"

// What setting the game up goes by, read off the disk: a copy the player
// picked, and the versions there are for the one in use.

namespace band3::launcher {

struct PickedCopy {
    // why it can't be used, for the player; empty when it can
    std::string problem;
    // what to use: what was picked, or the copy found in the folder picked
    std::filesystem::path path;
    // the version it plays with, or that it needs one
    ui::CopyChoice choice;
    // what the copy's own files are, when band3 can run them
    std::optional<content::GameVersion> own;
};
// `now`: the versions added, and the setting as it is
PickedCopy LookAtCopy(const std::filesystem::path& picked, const content::VersionSettings& now);

// for the Game version screen and the Settings row: the copy at `root`, with `settings`
ui::VersionFacts ReadVersionFacts(const std::filesystem::path& root, const content::VersionSettings& settings);

}
