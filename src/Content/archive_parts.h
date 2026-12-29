#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_source.h"

// Whether an archive's .ark parts are all there, by its header: a copy missing
// one crashes the game at the first file it wants from it.

namespace band3::content {

// The parts `header` ("gen/main_xbox.hdr") lists that are missing or cut
// short, as "main_xbox_3.ark (missing)" or "main_xbox_4.ark (cut short)", in
// its order. None when it can't be read as Rock Band 3's: the game is left to
// make of it what it does. The header is read once and kept while the size and
// time of `on_disk` stay the same: the header itself, or the disc image it's in.
std::vector<std::string> BadArchiveParts(const std::shared_ptr<const GameSource>& files, std::string_view header,
                                         const std::filesystem::path& on_disk);

}  // namespace band3::content
