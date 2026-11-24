#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rex {
class Runtime;
namespace filesystem {
class VirtualFileSystem;
}
}

// game:\ (and d:\) as the game sees them: the game data with a folder in the
// user data root over it. The SDK mounts the game data read-only, so files the
// game writes there (RB3 Deluxe's dx_settings.dta, its playlists, and the rest)
// were dropped. They go to <user_data_root>/game instead, and the game reads
// them back from there; everything else is read from the game data as before.
// A file the game data already has is copied there the first time the game
// writes it (Deluxe's dx_values.dta, which it ships), and the copy is what the
// game sees from then on; the game data itself is never changed.
//
// Between the two, read-only like the game data: the imports folder,
// assets\imports beside band3.exe, laid out as game:\ is (char\, world\,
// videos\...), for add-ons such as converted Rock Band 1/2 or Guitar Hero
// content kept with the install rather than in the user data. The writes
// folder's files win over its, and its over the game data's.

namespace band3 {

// the folder game:\ writes go to
std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root);

// the legacy imports folder: assets\imports beside band3.exe (it needn't exist)
std::filesystem::path GameImportsFolder();

// All read-only import layers mounted between GameWritesFolder and GameDataRoot,
// in precedence order: managed <user_data>/imports/<game>/game layers
// (rb2 -> rb1 -> gh3 -> gh2) followed by legacy assets\imports if present.
std::vector<std::filesystem::path> GameImportLayers(const std::filesystem::path& user_data_root);

// Call after the runtime is set up and before the game starts. Leaves game:\ as
// the SDK mounted it if the folder can't be created.
bool MountGameWrites(rex::Runtime& runtime);
// the same over game_data_root, with writes going to writes_folder and
// import_layers (highest priority first) read between them
bool MountGameWrites(rex::filesystem::VirtualFileSystem& vfs,
                     const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder,
                     std::vector<std::filesystem::path> import_layers);
// single-folder convenience overload
bool MountGameWrites(rex::filesystem::VirtualFileSystem& vfs,
                     const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder,
                     const std::filesystem::path& imports_folder = {});

// Whether game:\ has a file at path (relative to it, '\' or '/' between
// folders), as the game would open it: in the writes folder or the game data.
// It lists those folders when it mounts them, so a file put in the game data
// while band3 runs isn't there until the next launch. Without the mount, the
// game data alone, as the SDK mounts it.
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
