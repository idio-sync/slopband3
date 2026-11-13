#pragma once

// Several players on one part (duplicate_parts): src/Hooks/duplicate_parts.cpp.

namespace band3::duplicate_parts {

// The song loaded last has players sharing a part (a cloned or shared track),
// from its load until the next song's. Such a song saves nothing to the profile
// or online, and its score history runs don't count toward bests.
bool SongHasSharedPart();

}  // namespace band3::duplicate_parts
