#pragma once
// An Xbox 360 disc copied to a file (.iso) or installed to a hard drive (Games
// on Demand: a package naming the title, and its Data0000... files in a .data
// folder beside it), opened as a GameSource. Only the image's file table is
// read here; ExtentSource reads the files.
//
// Both hold the disc's file system (XDVDFS); a Games on Demand copy has tables
// of hashes between its blocks. The SDK reads them too, but only with its
// modules loaded, and it maps the whole image, where a drive unplugged while
// playing is a crash.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "src/Content/game_source.h"

namespace band3::content {

// what a Games on Demand package's header says
struct GodHeader {
    uint32_t title_id = 0;
    uint32_t data_files = 0;   // how many Data0000... files it has
    uint32_t start_block = 0;
    bool enhanced_layout = false;
};
// nullopt when the file isn't a Games on Demand package (DLC is a package too)
std::optional<GodHeader> ReadGodHeader(const std::filesystem::path& file);

// the Games on Demand package of `title_id` in `folder` or up to three folders
// below it: a drive's Content folder, the title's (45410914), or the
// package's own (00007000). Empty when there's none; DLC there isn't one.
std::filesystem::path FindGodPackage(const std::filesystem::path& folder, uint32_t title_id);

// The image at `path`: an .iso (by what's in it, not its name) or a Games on
// Demand package. Null, with why in `error`, when it's neither or is damaged:
// a sentence's end, as "isn't a disc image band3 can read".
std::shared_ptr<const GameSource> OpenDiscImage(const std::filesystem::path& path, std::string* error);

}  // namespace band3::content
