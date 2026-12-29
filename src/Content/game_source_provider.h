#pragma once
// A GameSource as the SDK takes one: the file tree it mounts as game:\
// (TitleApp::CreateGameSource), for a copy of the game that isn't a plain folder.

#include <memory>

#include <rex/filesystem/file_system_provider.h>

#include "src/Content/game_source.h"

namespace band3::content {

std::shared_ptr<rex::filesystem::IFileSystemProvider> GameSourceProvider(std::shared_ptr<const GameSource> source);

}  // namespace band3::content
