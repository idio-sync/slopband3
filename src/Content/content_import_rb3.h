#pragma once
// Rock Band 3 as Content Import's converter (tools/content_import) is given
// it: the copy and the version over it, as the game itself is played from
// them (src/Content/game_version.h). No SDK here, so the unit tests check it.

#include <string>
#include <vector>

#include "src/Content/game_version.h"

namespace band3::content_import {

// Which Rock Band 3 `files` are, the same as tools/content_import/sources/
// rb3.py's fingerprint: what was built from another is out of date. Empty
// without the game's main archive.
std::string Rb3Fingerprint(const content::GameSource& files);

// the converter's --rb3 and --rb3-version for `game`; none without the game in it
std::vector<std::string> Rb3Args(const content::Game& game);

}  // namespace band3::content_import
