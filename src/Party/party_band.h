#pragma once
#include <array>
#include <cstdint>
#include "menu_lock.h"

struct PPCContext;

// Who's in the game's band, for the party queue: which controllers have
// joined, what their panel is asking them, joining and leaving mid-song
// without stopping it, and the host's No Fail. The game's side of it is
// band3's hooks (party_band.cpp); the rest is any thread's.

namespace band3::party_queue {

struct BandMember {
    BandPlace place;
    int controller = -1;  // ControllerType: 0 drums, 1 guitar, 2 mic, 3 keys, 4 pro guitar
    int track = -1;       // TrackType, once they've a part
    int slot = -1;        // where their panel is, 0-3 from the left, once joined
    int panel_top = 0;    // how far down a 720 high screen it starts, while it's open
};

// from party.cpp. All off while the party queue is.
struct BandRules {
    bool on = false;
    bool no_fail = false;
    bool keep_playing = false;  // the song goes on while someone joining it chooses
    bool queue_screen = false;  // it's up
    bool hide_song_list = false;
};
void SetBandRules(const BandRules& rules);

BandPlace PlaceOf(uint32_t pad);
std::array<BandMember, Remote::kPlayers> Band();
// who the menus' buttons are pressed as: the band, without those whose own
// panel would take them while the queue screen is up
std::array<bool, Remote::kPlayers> PressingPads();
// the queue screen covers the menus: the mouse and keyboard leave them alone
bool QueueScreenUp();
// the party queue is on, and this controller isn't in the band: its Start joins
// rather than pauses
bool OutOfBand(uint32_t pad);
bool NoFail();
bool Locked();  // party_input.cpp's

// takes a player out of the band on the game's next frame, song or not. The
// last one stays: the menus need someone.
void RequestLeave(int pad);

// the hooks' side (game thread)
void RunBandFrame(PPCContext& ctx, uint8_t* base);
void OnSlotUpdateView(uint32_t slot);

}  // namespace band3::party_queue
