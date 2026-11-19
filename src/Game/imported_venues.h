#pragma once
// Imported Rock Band 1 and 2 venues in the game folder (world/venue/<class>/<name>_rb1|_rb2,
// as out/rb12_probe's grafts write them), and the venue_era setting's picks.
// The rules are src/Game/imported_venues_model.h's.

#include <string>
#include <string_view>
#include <vector>
#include "src/Game/imported_venues_model.h"

namespace band3::imported_venues {

// Those whose scene file is there, found the first time it's asked (the game
// folder lists its files when it mounts)
const std::vector<Venue>& Found();

// The venue venue_era plays instead of the game's own pick, or empty to keep it
std::string EraPick(std::string_view game_pick);

// Whether an imported venue (or theater) by this name is in the game folder, whole
bool Available(std::string_view name);

// A random venue of forced_venue's group theater, rb1 or rb2; empty if none is imported
std::string GroupPick(std::string_view group);

}  // namespace band3::imported_venues
