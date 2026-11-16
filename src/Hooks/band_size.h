#pragma once
#include <cstdint>

struct PPCContext;

namespace band3::band_size {

// Each frame, on the game thread (frame_counter.cpp's App::DrawRegular): while
// Discord's Ask to Join runs (discord::JoinActive), about twice a second, tells
// it how many players are in the band: the users in BandUserMgr's four slots,
// which in an online band are the other games' players too, as the band at a
// song's start (rb3e_events.cpp's ReadBandInfo) has them.
void RunFrame(PPCContext& ctx, uint8_t* base);

}
