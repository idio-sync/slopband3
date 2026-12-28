#pragma once
#include <cstdint>

// The song mix: how loud each part of a song's recording plays (mix_drums and
// the rest, Settings > Audio > Song mix). The sums only; src/Hooks/song_mix.cpp
// puts them on the game's channels.

namespace band3::audio::song_mix {

enum class Part { kDrums, kBass, kGuitar, kKeys, kVocals, kBacking };
constexpr int kPartCount = 6;

// The game's AudioType, as a SongInfo's tracks have it (rb3-xenon,
// src/system/beatmatch/TrackType.h). Whatever isn't one of the parts players
// play (its "fake" and "multi") is backing.
constexpr Part PartOf(uint32_t audio_type) {
    switch (audio_type) {
    case 0: return Part::kDrums;
    case 1: return Part::kGuitar;
    case 2: return Part::kBass;
    case 3: return Part::kVocals;
    case 4: return Part::kKeys;
    default: return Part::kBacking;
    }
}

// the game's own floor for a fader: nothing is heard
constexpr float kSilentDb = -96.0f;

// `percent` (held to 0-100) as a fader has it, in dB: a plain multiplier, as
// game_volume is, so 50 is half the level (-6 dB); 0 is silence
float FaderDb(int percent);

}  // namespace band3::audio::song_mix
