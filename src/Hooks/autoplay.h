#pragma once

#include <cstdint>
#include <string_view>

// The test harness's autoplay (src/Hooks/autoplay.cpp): the autoplay setting
// for every player, autoplay_players for some.

struct PPCContext;

namespace band3::autoplay {

// autoplay_players' list ("1,4": the band's slots 1-4, as the harness's state
// shows the band) has band slot `slot` (from 0)
bool Listed(std::string_view list, int slot);

// App::DrawRegular, each frame (frame_counter.cpp): when autoplay or
// autoplay_players changes during a song, each player is switched to match
// at once, as the game's debug menus switch them
void RunFrame(PPCContext& ctx, uint8_t* base);

}  // namespace band3::autoplay
