#pragma once

#include <array>
#include <cstdint>
#include "src/Hooks/blitz_model.h"

// Blitz (gamepad_blitz): one player on a gamepad plays all of a song's
// instruments, changing between them with LB and RB: src/Hooks/blitz.cpp. The
// rules are blitz_model.h's; the two-lane chart it's played on, two_lanes.cpp's.

struct PPCContext;

namespace band3::blitz {

// The setting is on and the game is in Quickplay, where Blitz is played
// (two_lanes.cpp, as a song's charts are made).
bool WantedNow(uint8_t* base);

// The song being loaded is played in Blitz, by the player on `pad`, whose track
// is `track` (two_lanes.cpp).
void Begin(uint32_t song_data, int32_t track, int pad);

// A new song is loading: the last one's Blitz is over (two_lanes.cpp).
void ForgetSong();

// SongDB::PostLoad has run (head_to_head.cpp): gets the parts ready.
void OnSongReady(PPCContext& ctx, uint8_t* base, uint32_t song_db);

// Game::Restart has run (head_to_head.cpp): the song starts, or starts over.
void OnRestart();

// A song is being played in Blitz, or its results are up: nobody can fail
// (head_to_head.cpp) or join (duplicate_parts.cpp).
bool Playing(uint8_t* base);

// SongDB::NextPhraseIndexAfter (head_to_head.cpp): the overdrive phrase `index`
// of the player's track lies past the last note of the part being played.
// Another part's phrases aren't made for its notes, and the game reads notes
// until one is past the phrase, so it would read past the last.
bool PhrasePastNotes(uint8_t* base, uint32_t song_db, int32_t track, int32_t index);

// Scoring::ComputeStarThresholds has run (unlocks.cpp): the star scores are
// Blitz's.
void OnStarScores(PPCContext& ctx, uint8_t* base, uint32_t scoring);

// MasterAudio::SetTrack(guid, track) is about to run (duplicate_parts.cpp): the
// player on `track` takes its stem.
void OnStem(uint8_t* base, uint32_t audio, uint32_t guid, int32_t track);

// MasterAudio::SetFX(track, core, on) is about to run (duplicate_parts.cpp): the
// overdrive's reverb on that stem.
void OnReverb(int32_t track, bool on);

// While one of these is around, the rolls SongData looks up by the track in r4
// are those of the part being played, at the player's difficulty.
class PartRolls {
public:
    PartRolls(PPCContext& ctx, uint8_t* base);
    ~PartRolls();
    PartRolls(const PartRolls&) = delete;
    PartRolls& operator=(const PartRolls&) = delete;

private:
    uint8_t* base_;
    uint32_t at_ = 0;  // the difficulty changed for it, and what it was
    uint32_t was_ = 0;
};

// The song as its look needs it (blitz_road.cpp). Game thread.
struct RoadSong {
    const Run& run;
    int current;
    uint32_t song_data;
    int32_t track;
    // the difficulty of the track that each part's chart is at
    const std::array<uint32_t, kParts>& at;
};
// a song is being played in Blitz, with blitz_road on as it loaded; the other is
// only for while it is
bool RoadOn();
RoadSong RoadSongNow();

// Where the road is in the game's 1280x720 picture (blitz_road.cpp), for what
// the overlay puts on it
struct RoadPlane {
    bool on = false;
    // from (x, y, 1), across the road and along it from the strikeline, to a
    // picture's (x, y, 1) times the distance; three rows of three
    std::array<float, 9> to_picture{};
    std::array<float, kParts> middle{};  // each part's road's x
    float across = 1;                    // how much longer a length is in x than along y
};

// What the game thread hands the overlay (blitz_hud.cpp) about every frame
struct Snapshot {
    struct PartNow {
        bool has = false;
        int level = 1;
        float fill = 0;  // toward the next multiplier, 0 to 1
        bool at_cap = false;
        bool resting = false;
    };
    bool show = false;
    bool road = false;  // the parts are side by side (blitz_road)
    std::array<PartNow, kParts> parts;
    int current = 0;
    int cap = kFirstCap;
    int lowest = 1;  // of the parts that count at the checkpoint, 0 for none
    int next_cap = kFirstCap;  // the cap if the checkpoint were now
    float done = 0;            // of the way to the checkpoint, 0 to 1
    int stretch = 1, stretches = 1;
    int streak = 0;
    bool on_fire = false;
    // these count up, so the overlay can tell a new one
    uint32_t checkpoints = 0;
    uint32_t bonuses = 0;
    int bonus = 0;  // the last one's points
    RoadPlane plane;
};
Snapshot Now();

}  // namespace band3::blitz
