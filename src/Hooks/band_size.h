#pragma once
#include <cstdint>

struct PPCContext;

namespace band3::band_size {

// Each frame, on the game thread (frame_counter.cpp's App::DrawRegular): notes
// which of this machine's players are in the band (input::SetPlayersInBand), for
// the presses band3 makes for a player. And while
// Discord's Ask to Join runs (discord::JoinActive) or LAN Play does
// (lan::Running), about twice a second, counts the players in the band: the
// users in BandUserMgr's four slots, which in an online band are the other
// games' players too, as the band at a song's start (rb3e_events.cpp's
// ReadBandInfo) has them. Discord is told; LAN Play asks Players. Under the
// test harness, its state's band is kept up to date the same way.
void RunFrame(PPCContext& ctx, uint8_t* base);

// The last count, 0 before the first; any thread
int Players();

}
