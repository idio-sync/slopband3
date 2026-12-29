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

// Setup's search: the copies of the game on this PC (disc images named like
// it, Games on Demand copies, and folders it was extracted to, by their
// gen/main_xbox.hdr), looked for breadth first from the drives down to a
// depth, for a while at most, so a large drive doesn't keep the player
// waiting; and what a folder holds, to browse to one by hand.

namespace band3::launcher {

// the folder holds Rock Band 3's game data: gen/main_xbox.hdr is in it
bool HoldsGame(const std::filesystem::path& folder);
// the folder is a Games on Demand copy of Rock Band 3: named for its title,
// with the game's package in it (not just its DLC)
bool HoldsGamesOnDemand(const std::filesystem::path& folder);
// the folder holds a game version's files: default.xex and gen/patch_xbox.hdr
bool HoldsVersion(const std::filesystem::path& folder);

struct SearchLimits {
    // how many folder levels below a root are looked in: enough for
    // C:\Users\name\Documents\Games\Rock Band 3
    int depth = 6;
    // how long the whole search may take
    std::chrono::milliseconds time{8000};
    // how many folders it may open
    size_t max_folders = 40000;
};

struct FoundCopies {
    std::vector<std::filesystem::path> disc_images;  // .iso files named like Rock Band 3
    std::vector<std::filesystem::path> on_demand;    // Games on Demand copies' folders
    std::vector<std::filesystem::path> folders;      // extracted
};
// the copies under `roots` (the roots too), nearest first; the system's
// folders and hidden ones are passed over. `stop`, when set, ends the search
// early; `looked_in`, when given, counts the folders looked in as it goes.
FoundCopies FindGameCopies(std::span<const std::filesystem::path> roots, const SearchLimits& limits,
                           const std::atomic<bool>* stop = nullptr, std::atomic<size_t>* looked_in = nullptr);

// a folder's folders, by name ignoring case; hidden and system ones left out
std::vector<std::filesystem::path> ListFolders(const std::filesystem::path& folder);
// a folder's files with this extension (".iso"), by name ignoring case
std::vector<std::filesystem::path> ListFiles(const std::filesystem::path& folder, std::string_view extension);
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
