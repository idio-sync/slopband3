#pragma once

#include <cstdint>
#include "generated/band3_init.h"

// Where Rock Band 3 (Xbox 360, TU5) keeps a few things band3's song hooks read:
// the Game, its band's players, their users and tracks, and the
// PlayerTrackConfigList that hands players their tracks. Shared by autoplay.cpp,
// duplicate_parts.cpp and head_to_head.cpp.

namespace band3::guest {

constexpr uint32_t kTheGame = 0x82E02128;        // Game*
constexpr uint32_t kTheGameConfig = 0x82E02418;  // GameConfig*

// Game: its Band* +0xDC; Band: mActivePlayers (vector<Player*>) +0x2C
constexpr uint32_t kGameBand = 0xDC;
constexpr uint32_t kBandActivePlayers = 0x2C;

// Player: mUser (BandUser*) +0x260, the track it plays (Player::SetTrack) +632
constexpr uint32_t kPlayerUser = 0x260;
constexpr uint32_t kPlayerTrack = 632;

// BandUser: mTrackType +16
constexpr uint32_t kBandUserTrackType = 16;

// TrackType
constexpr uint32_t kTrackVocals = 3;
constexpr uint32_t kTrackNone = 10;  // and above: none, pending

// GameConfig: its PlayerTrackConfigList* +40. PlayerTrackConfigList: its
// configs +48 begin, +52 end, 36 bytes each: a config's TrackType +16, the
// track it was handed +32
constexpr uint32_t kGameConfigTrackConfigs = 40;
constexpr uint32_t kTrackConfigsBegin = 48;
constexpr uint32_t kTrackConfigsEnd = 52;
constexpr uint32_t kTrackConfigSize = 36;
constexpr uint32_t kTrackConfigType = 16;
constexpr uint32_t kTrackConfigTrack = 32;

// The Game's band's players (Player*), in the band's order, each passed to
// `fn`; none outside a song (no Game, or no band yet)
template <typename Fn>
void ForEachBandPlayer(uint8_t* base, Fn&& fn) {
    const uint32_t game = REX_LOAD_U32(kTheGame);
    const uint32_t band = game ? REX_LOAD_U32(game + kGameBand) : 0;
    if (!band) return;
    const uint32_t end = REX_LOAD_U32(band + kBandActivePlayers + 4);
    for (uint32_t p = REX_LOAD_U32(band + kBandActivePlayers); p && p < end; p += 4) {
        if (const uint32_t player = REX_LOAD_U32(p)) fn(player);
    }
}

// the PlayerTrackConfigList the game hands tracks out by, or 0
inline uint32_t TrackConfigs(uint8_t* base) {
    const uint32_t config = REX_LOAD_U32(kTheGameConfig);
    return config ? REX_LOAD_U32(config + kGameConfigTrackConfigs) : 0;
}

// MasterAudio: its SongData* +60. Its Hit, Miss, Pass, ReleaseGem and SetTrack
// are called on its BeatMasterSink, 4 bytes in; everything else on the
// MasterAudio itself.
constexpr uint32_t kMasterAudioSongData = 60;
constexpr uint32_t kMasterAudioSink = 4;

}  // namespace band3::guest
