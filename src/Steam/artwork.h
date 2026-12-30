#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "src/Net/update_install.h"

// The artwork Steam shows band3's entry with: five images from SteamGridDB's
// Rock Band 3 page (steamgriddb.com/game/5266955), downloaded as the entry is
// made. They're never in the repository or a build. Each is one exact file: its
// size and SHA-256 are built in, so one changed or replaced there is refused.
//
// Steam reads them from userdata/<account>/config/grid, named by the entry's
// id: <id>p.png, <id>.png, <id>_hero.png...

namespace band3::steam {

struct ArtPiece {
    std::string_view what;    // "cover"
    std::string_view suffix;  // what its file's name has after the id: "p"
    // where it's downloaded from; its name's extension is the file's
    update::Asset asset;
};
std::span<const ArtPiece> ArtSet();
inline constexpr std::string_view kIconPiece = "icon";

// the piece's file in `grid` (the entry's config/grid folder)
std::filesystem::path ArtFile(const std::filesystem::path& grid, uint32_t appid, const ArtPiece& piece);
// the file Steam has for the piece already, the player's own maybe, whatever
// kind of image it is; empty for none
std::filesystem::path ArtThere(const std::filesystem::path& grid, uint32_t appid, const ArtPiece& piece);
// the pieces with no file there
std::vector<const ArtPiece*> MissingArt(const std::filesystem::path& grid, uint32_t appid);

// Puts the pieces downloaded to `from` (each under its asset's name) in `grid`,
// but over nothing that's there; the files made.
std::vector<std::filesystem::path> PutArt(const std::filesystem::path& from, const std::filesystem::path& grid,
                                          uint32_t appid);

}
