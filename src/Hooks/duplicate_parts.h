#pragma once

#include <cstdint>

// Several players on one part (duplicate_parts): src/Hooks/duplicate_parts.cpp.

struct PPCContext;

namespace band3::duplicate_parts {

// DataArray::Execute (DTAFunctions.cpp): runs Rock Band 3 Deluxe's commands that
// make and add a player's note counter with that player's own key when a part
// has several players. True when it ran the command.
bool RunDeluxeCommand(PPCContext& ctx, uint8_t* base);

// The song loaded last has players sharing a part (a cloned or shared track),
// from its load until the next song's. Such a song saves nothing to the profile
// or online, and its score history runs don't count toward bests.
bool SongHasSharedPart();

// The band is online, or can be joined online (NetSession::IsLocal's tests),
// where parts aren't shared: the peers build their own tracks.
bool BandOnline();

}  // namespace band3::duplicate_parts
