#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Find Rock Band 3's search: the folders on this PC that hold the game (its
// gen/main_xbox.hdr), looked for breadth first from the drives down to a
// depth, for a while at most, so a large drive doesn't keep the player
// waiting; and the folders a folder holds, to browse to one by hand.

namespace band3::launcher {

// the folder holds Rock Band 3's game data: gen/main_xbox.hdr is in it
bool HoldsGame(const std::filesystem::path& folder);

struct SearchLimits {
    // how many folder levels below a root are looked in: enough for
    // C:\Users\name\Documents\Games\Rock Band 3
    int depth = 6;
    // how long the whole search may take
    std::chrono::milliseconds time{8000};
    // how many folders it may open
    size_t max_folders = 40000;
};

// the folders under `roots` (the roots too) that hold the game, nearest
// first; the system's folders and hidden ones are passed over. `stop`, when
// set, ends the search early; `looked_in`, when given, counts the folders
// looked in as it goes; `disc_images`, when given, gets the .iso files named
// like Rock Band 3 it passes, the copy a player hasn't extracted yet.
std::vector<std::filesystem::path> FindGameFolders(std::span<const std::filesystem::path> roots,
                                                   const SearchLimits& limits,
                                                   const std::atomic<bool>* stop = nullptr,
                                                   std::atomic<size_t>* looked_in = nullptr,
                                                   std::vector<std::filesystem::path>* disc_images = nullptr);

// a folder's folders, by name ignoring case; hidden and system ones left out
std::vector<std::filesystem::path> ListFolders(const std::filesystem::path& folder);
// a folder's disc images (.iso files), by name ignoring case
std::vector<std::filesystem::path> ListDiscImages(const std::filesystem::path& folder);
// a file named like Rock Band 3: "Rock Band 3 (USA).iso", "rb3.iso"
bool NamedLikeRockBand3(const std::filesystem::path& file);

// where a search starts: the drives on Windows; elsewhere the home folder and
// the mounted drives
std::vector<std::filesystem::path> SearchRoots();

// a drive as Find Rock Band 3 lists it: "D:\  Games · 1.8 TB", its name and
// size where they're known (0 bytes: not known)
std::string DriveText(std::string_view root, std::string_view label, uint64_t bytes);
// a search root's DriveText, read off the drive (its name only on Windows)
std::string DescribeRoot(const std::filesystem::path& root);

}
