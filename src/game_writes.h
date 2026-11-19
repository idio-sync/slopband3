#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
// rexglue v0.11 has no way to layer one folder over another, so band3 mounts
// the writes folder on its own (kWritesDevice) and its hooks of the game's file
// calls (src/Hooks/game_overlay.cpp) send each game:\ open where it belongs
// (src/Content/game_overlay_paths.h).

namespace band3 {

// where the writes folder is mounted for the game
inline constexpr const char* kWritesDevice = "\\Device\\Band3Writes";

// the folder game:\ writes go to
std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root);

// Mounts the writes folder (made if missing) for game:\ and starts sending the
// game's writes there. Call once the title's file system is set up and before
// the game starts. False, leaving game:\ the game data alone, if the folder
// can't be made or mounted.
bool MountGameWrites(rex::filesystem::IFileSystem& fs, const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder);

// game:\ as MountGameWrites set it up, for the hooks; null before it, or if it failed
struct GameOverlay {
    rex::filesystem::IFileSystem* fs = nullptr;
    std::string game_device;  // what game: links to: the SDK's mount of the game data
    std::filesystem::path data;
    std::filesystem::path writes;
};
const GameOverlay* ActiveGameOverlay();

// Whether game:\ has a file at path (relative to it, '\' or '/' between
// folders), as the game would open it: in the writes folder or the game data.
// Without the mount, the game data alone, as the SDK mounts it.
bool GameFileExists(std::string_view path);

// The names of the files (not folders) in game:\'s folder at path, listed as
// GameFileExists sees them: the writes folder's and the game data's together.
// Empty if there's no such folder.
std::vector<std::string> GameFolderFiles(std::string_view path);

// The same for the folders in it.
std::vector<std::string> GameFolderDirs(std::string_view path);

// A game:\ file's bytes, as GameFileExists finds it; nothing if there's none
// or it can't be read.
std::optional<std::vector<uint8_t>> ReadGameFile(std::string_view path);

}
