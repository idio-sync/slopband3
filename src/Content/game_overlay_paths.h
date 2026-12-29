#pragma once
// How band3 routes a game:\ path on rexglue v0.11 (src/Hooks/game_overlay.cpp):
// game:\ is the game data with the writes folder (<user data>/game) over it, as
// v0.10's game:\ device did (src/game_writes.h). v0.11 mounts the game data
// read-only and has no way to layer a folder over it, so band3 decides, per
// open, whether the game data's file, the writes folder's, or both are meant.
// No SDK here, so the unit tests check it.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_source.h"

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

// game:\'s folders: the writes folder over the read-only ones, which win in
// order: the content imports' layers (src/game_writes.h's GameImportLayers),
// then the game data, last. `hidden` (relative to game:\, `\` between
// folders) are what the game data holds that game:\ doesn't show: an imports
// layer kept inside it (a package's assets\imports).
struct GameLayers {
    std::filesystem::path writes;
    std::vector<std::filesystem::path> read_only;
    std::vector<std::string> hidden;
    // the game data's files when it isn't a plain folder (a disc image): the
    // last of read_only is then only its name
    std::shared_ptr<const GameSource> data = nullptr;
};

// the paths of `layers` inside `data`, relative to it, for GameLayers::hidden
std::vector<std::string> HiddenIn(const std::filesystem::path& data,
                                  const std::vector<std::filesystem::path>& layers);

// what read-only layer `index` has at `relative`: nothing in the game data's
// hidden folders
Presence PresenceInLayer(const GameLayers& layers, size_t index, std::string_view relative);

// the first read-only layer with something at `relative` (none: kNone), and
// how many of them have a directory there
struct ReadOnlyFind {
    Presence presence = Presence::kNone;
    size_t layer = 0;
    size_t directories = 0;
};
ReadOnlyFind FindReadOnly(const GameLayers& layers, std::string_view relative);

// the names a listing of game:\'s folder at `relative` leaves out (GameLayers::hidden)
std::vector<std::string> HiddenChildren(const GameLayers& layers, std::string_view relative);

// game:\ read on the host, as the game sees it: whether it has a file, its
// folders' files and folders (each name once, the first layer's spelling),
// and a file's bytes (nullopt if there's none or it can't be read)
bool GameFileExistsIn(const GameLayers& layers, std::string_view relative);
std::vector<std::string> GameFolderFilesIn(const GameLayers& layers, std::string_view relative);
std::vector<std::string> GameFolderDirsIn(const GameLayers& layers, std::string_view relative);
std::optional<std::vector<uint8_t>> ReadGameFileIn(const GameLayers& layers, std::string_view relative);

// Copies read-only layer `layer`'s file at `relative` to `to`, whose folder
// must be there: false, with nothing left at `to`, when it can't. Through a
// name beside it first, so a copy cut short is never taken as the whole file.
bool CopyLayerFile(const GameLayers& layers, size_t layer, std::string_view relative,
                   const std::filesystem::path& to, std::string& error);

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
