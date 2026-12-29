#pragma once
// The player's copy of Rock Band 3 from the game_data_root setting: a folder
// it was extracted to, an .iso, or a Games on Demand copy (its package, or a
// folder holding it). Everything on the host that reads the game's files opens
// them through this, by that same path.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "src/Content/game_source.h"

namespace band3::content {

inline constexpr uint32_t kRockBand3Title = 0x45410914;

// what a path is as a copy of the game, by what's there
enum class CopyKind {
    kNone,        // nothing there, or a file that isn't a disc image
    kFolder,      // a folder, whether or not the game's in it
    kDiscImage,   // an .iso
    kGamesOnDemand,
};

struct GameCopy {
    CopyKind kind = CopyKind::kNone;
    // the .iso or the Games on Demand package; the folder for kFolder
    std::filesystem::path file;
    // never null: with nothing in it for kNone
    std::shared_ptr<const GameSource> files;
    // why a disc image couldn't be opened: a sentence's end ("isn't an Xbox
    // 360 disc image"); empty otherwise
    std::string error;
};

// The copy at `path`. A disc image is read once and kept while its size and
// time stay the same, so this may be asked every frame. A folder with an
// extracted game in it is that, whatever else it holds.
GameCopy OpenGameCopy(const std::filesystem::path& path);

// The files of the copy at `path` when they can't be read as a plain folder's
// (GameLayers::data, and what the SDK mounts); null when they can.
std::shared_ptr<const GameSource> GameDataFiles(const std::filesystem::path& path);

}  // namespace band3::content
