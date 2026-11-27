#pragma once
// A game:\ directory that both the writes folder and the game data have, as the
// game opens it on rexglue v0.11 (src/Hooks/game_overlay.cpp): the writes
// folder's directory, listing its children and then the game data's, a name
// already listed (any case) left out, so a file the game wrote over one of the
// game data's is listed once, as the writes folder's. Everything but listing
// is the writes folder's directory's.

#include <memory>
#include <string>
#include <vector>

#include <rex/filesystem/file.h>

namespace band3::content {

std::unique_ptr<rex::filesystem::IFile> MergedDirectory(std::unique_ptr<rex::filesystem::IFile> writes,
                                                        std::unique_ptr<rex::filesystem::IFile> data);

// The same over any number of folders (game:\ with the content imports'
// layers): `first`'s directory, listing its children, then each of `others`'
// in order, a name already listed (any case) left out, and `hidden_in_last`
// (any case) left out of the last of `others`' (the game data's imports
// folder, which game:\ doesn't show).
std::unique_ptr<rex::filesystem::IFile> MergedDirectory(
    std::unique_ptr<rex::filesystem::IFile> first, std::vector<std::unique_ptr<rex::filesystem::IFile>> others,
    std::vector<std::string> hidden_in_last);

}  // namespace band3::content
