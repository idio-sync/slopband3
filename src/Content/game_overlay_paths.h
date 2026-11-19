#pragma once
// How band3 routes a game:\ path on rexglue v0.11 (src/Hooks/game_overlay.cpp):
// game:\ is the game data with the writes folder (<user data>/game) over it, as
// v0.10's game:\ device did (src/game_writes.h). v0.11 mounts the game data
// read-only and has no way to layer a folder over it, so band3 decides, per
// open, whether the game data's file, the writes folder's, or both are meant.
// No SDK here, so the unit tests check it.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::content {

// The path below game:\ (`\` between folders, no `.` or empty parts, UTF-8:
// a Latin-1 name, as a custom song's "é", is read as Latin-1) for a path
// starting `game:` or `d:` (any case), or `game_device` (the SDK's mount of
// the game data, which game: links to). "" for game:\ itself; nullopt for
// any other path.
std::optional<std::string> GameRelativePath(std::string_view guest_path,
                                            std::string_view game_device);

// what a folder has at a path
enum class Presence { kNone, kFile, kDirectory };

// what an open asks for
struct OpenIntent {
    bool write = false;          // write, append or any access that changes the file
    bool create = false;         // the disposition may create it
    bool keep_contents = true;   // false for supersede and overwrite, which empty it
    bool directory = false;      // a directory is asked for
};

enum class Route {
    kData,              // the game data, as the SDK mounts it (read-only)
    kWrites,            // the writes folder
    kCopyUpThenWrites,  // the game data's file copied to the writes folder first
    kParentsThenWrites, // the writes folder, its folders made first
    kMerged,            // a directory both have: band3's listing of both
};

Route RouteOpen(const OpenIntent& intent, Presence writes, Presence data);

// `relative` (`\` or `/` between folders, UTF-8 or Latin-1) as a host path under `folder`
std::filesystem::path HostPathIn(const std::filesystem::path& folder, std::string_view relative);

// What a host folder has at `relative` (`\` or `/` between folders)
Presence PresenceIn(const std::filesystem::path& folder, std::string_view relative);

// game:\ as the game sees it, read on the host: whether it has a file at
// `relative`, and the names of the files (not folders) in its folder at
// `relative`, the writes folder's and the game data's each once
bool GameFileExistsIn(const std::filesystem::path& writes, const std::filesystem::path& data,
                      std::string_view relative);
std::vector<std::string> GameFolderFilesIn(const std::filesystem::path& writes,
                                           const std::filesystem::path& data,
                                           std::string_view relative);
// the same for its folders
std::vector<std::string> GameFolderDirsIn(const std::filesystem::path& writes,
                                          const std::filesystem::path& data,
                                          std::string_view relative);
// the bytes of the file GameFileExistsIn finds; nullopt if there's none or it
// can't be read
std::optional<std::vector<uint8_t>> ReadGameFileIn(const std::filesystem::path& writes,
                                                   const std::filesystem::path& data,
                                                   std::string_view relative);

}  // namespace band3::content
