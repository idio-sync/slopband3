#pragma once

#include <cstdint>

// Two lanes (gamepad_two_lanes): guitar and bass on two lanes for a player on a
// gamepad, as Rock Band Blitz plays: src/Hooks/two_lanes.cpp.

struct PPCContext;

namespace band3::two_lanes {

// SongData::PostLoad (duplicate_parts.cpp): a new song is loading, so the last
// one's two-lane tracks are forgotten.
void ForgetSong();

// SongDB::PostLoad (head_to_head.cpp), before the game works out anything per
// note: puts the charts of the players it's for on two lanes.
void OnSongLoaded(PPCContext& ctx, uint8_t* base, uint32_t song_data);

// Track `clone` has just been made a copy of `source` (duplicate_parts.cpp),
// for a player joining mid-song: if that was on two lanes, the copy gets the
// song's own five back.
void OnTrackCloned(uint8_t* base, uint32_t song_data, uint32_t source, uint32_t clone);

// A player joined mid-song and has their track: which gamepads play two lanes
// is worked out again.
void OnPlayerJoined(PPCContext& ctx, uint8_t* base);

// The song loaded last has a player on two lanes, from its load until the next
// song's. It saves nothing to the profile or online: the chart is an easier one.
bool SongHasTwoLanes();

// `track`, of the song loaded last, is on two lanes; its player's run stays out
// of score history.
bool OnTwoLanes(int32_t track);

}  // namespace band3::two_lanes
