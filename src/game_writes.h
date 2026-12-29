#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_overlay_paths.h"

namespace rex::filesystem {
class IFileSystem;
}

// game:\ (and d:\) as the game sees them: the game data with a folder in the
// user data root over it. The SDK mounts the game data read-only, so files the
// game writes there (RB3 Deluxe's dx_settings.dta, its playlists, and the rest)
// would be dropped. They go to <user_data_root>/game instead, and the game reads
// them back from there; everything else is read from the game data as before.
// A file the game data already has is copied there the first time the game
// writes it (Deluxe's dx_values.dta, which it ships), and the copy is what the
// game sees from then on; the game data itself is never changed.
//
// Between the two, read-only like the game data: the content imports' layers
// (GameImportLayers), laid out as game:\ is (char\, world\, videos\...), for
// converted Rock Band 1/2 or Guitar Hero content. The writes folder's files win
// over theirs, and theirs, in order, over the game data's.
//
// rexglue v0.11 has no way to layer one folder over another, so band3 mounts
// the writes folder and each import layer on their own (kWritesDevice,
// kImportDevicePrefix) and its hooks of the game's file calls
// (src/Hooks/game_overlay.cpp) send each game:\ open where it belongs
// (src/Content/game_overlay_paths.h).

namespace band3 {

// where the writes folder is mounted for the game
inline constexpr const char* kWritesDevice = "\\Device\\Band3Writes";
// where import layer N is mounted, read-only: this and N
inline constexpr const char* kImportDevicePrefix = "\\Device\\Band3Import";

// the folder game:\ writes go to
std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root);

// the folder the game versions added to band3 are kept in (src/Content/game_version.h)
std::filesystem::path GameVersionsFolder(const std::filesystem::path& user_data_root);

// the legacy imports folder: assets\imports beside band3.exe (it needn't exist)
std::filesystem::path GameImportsFolder();

// All read-only import layers read between GameWritesFolder and GameDataRoot,
// in precedence order: managed <user_data>/imports/<game>/game layers
// (rb2 -> rb1 -> gh3 -> gh2) followed by legacy assets\imports if present.
std::vector<std::filesystem::path> GameImportLayers(const std::filesystem::path& user_data_root);

// Mounts the writes folder (made if missing) and the import layers (highest
// priority first; one that isn't a folder is left out) for game:\ and starts
// sending the game's opens there. Call once the title's file system is set up
// and before the game starts. False, leaving game:\ the game data alone, if
// the writes folder can't be made or mounted.
bool MountGameWrites(rex::filesystem::IFileSystem& fs, const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder,
                     const std::vector<std::filesystem::path>& import_layers = {});

// game:\ as MountGameWrites set it up, for the hooks; null before it, or if it failed
struct GameOverlay {
    rex::filesystem::IFileSystem* fs = nullptr;
    std::string game_device;  // what game: links to: the SDK's mount of the game data
    std::filesystem::path data;
    std::filesystem::path writes;
    // the import layers mounted, in order, and the device each is mounted at
    std::vector<std::filesystem::path> imports;
    std::vector<std::string> import_devices;
    // the folders game:\ reads, for game_overlay_paths.h: the import layers,
    // then the game data, which hides the import layers inside it
    content::GameLayers layers;

    // the device read-only layer `index` (content::GameLayers::read_only's) is mounted at
    const std::string& LayerDevice(size_t index) const {
        return index < import_devices.size() ? import_devices[index] : game_device;
    }
};
const GameOverlay* ActiveGameOverlay();

// Whether game:\ has a file at path (relative to it, '\' or '/' between
// folders), as the game would open it: in the writes folder, an import layer
// or the game data. Without the mount, the game data alone, as the SDK mounts it.
bool GameFileExists(std::string_view path);

// The names of the files (not folders) in game:\'s folder at path, listed as
// GameFileExists sees them: every layer's together, each name once.
// Empty if there's no such folder.
std::vector<std::string> GameFolderFiles(std::string_view path);

// The same for the folders in it.
std::vector<std::string> GameFolderDirs(std::string_view path);

// A game:\ file's bytes, as GameFileExists finds it; nothing if there's none
// or it can't be read.
std::optional<std::vector<uint8_t>> ReadGameFile(std::string_view path);

}
