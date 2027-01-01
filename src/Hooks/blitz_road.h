#pragma once

#include <cstdint>
#include "src/Hooks/blitz.h"

// Blitz's look (blitz_road): the song's parts side by side on one road, each in
// its own color, as in Rock Band Blitz: src/Hooks/blitz_road.cpp. Game thread.

namespace band3::blitz {

// A new song is loading: what was found in the last one's highway may be gone
// (blitz.cpp).
void ForgetRoad();

// Where the road was last drawn; not on when it wasn't, or was too long ago
RoadPlane PlaneNow();

// The lane whose gems the player's are drawn with: the part's color's, whichever
// lane they're in (open_tap_notes.cpp's GemManager::GetWidgetName). `slot` itself
// outside Blitz.
int RoadSlot(int slot);

}  // namespace band3::blitz
