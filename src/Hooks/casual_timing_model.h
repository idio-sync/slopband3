#pragma once

#include <algorithm>
#include <cstdint>

// Casual timing's window maths, apart from the hooks (src/Hooks/casual_timing.cpp)
// so it can be tested. Rock Band 3 gives each note the track's window, its
// "slop" (100 ms, 125 on Pro Guitar), on both sides, but shrinks it where notes
// are close: a note counts as missed half way to the next one
// (TrackWatcherImpl::CheckForPasses), and an input is judged against the
// nearest note (GameGemList::ClosestMarkerIdx). Here neither side shrinks below
// a minimum, and where windows then overlap an input goes to the earliest note
// still open (rb3-xenon, src/system/beatmatch). Times are in ms.

namespace band3::casual_timing {

// The minimum window to use on a track: never wider than the track's own.
inline float Floor(float window_ms, float slop_ms) {
    return std::clamp(window_ms, 0.0f, std::max(slop_ms, 0.0f));
}

// When a note at `t` counts as missed. `slop_i` is the game's Slop(i) for it
// (the track's window less the sync offset, more on some guitar notes); the
// next note is at `t_next` when `has_next`. With `floor` 0 this is the game's
// own sum.
inline float PassTime(float t, float slop_i, bool has_next, float t_next, float sync,
                      float floor) {
    if (!has_next) return t + slop_i;
    const float half_way = (t + t_next) / 2.0f - sync;
    return std::min(t + slop_i, std::max(half_way, t + floor - sync));
}

struct Gem {
    float ms;
    bool played;
    bool playable;  // by this track's player, and not in a coda
    uint32_t slots; // a bit per lane or pad
};

// The note an input at `q` (the input's time plus the sync offset, as the game
// asks ClosestMarkerIdx) goes to: the earliest one from `first` on, unplayed and
// playable, whose window holds `q`. A window reaches `slop` early and, late,
// half way to the next later note but at least `floor`, never past `slop`. With
// `pad` 0 or more, only notes on that pad count (drums). -1 when none does.
inline int Pick(const Gem* gems, int count, int first, float q, float slop, float floor,
                int pad = -1) {
    for (int i = std::max(first, 0); i < count; i++) {
        const Gem& gem = gems[i];
        if (gem.ms - q > slop) break;
        if (gem.played || !gem.playable) continue;
        if (pad >= 0 && !(gem.slots & (1u << pad))) continue;
        float late = slop;
        for (int j = i + 1; j < count; j++) {
            if (gems[j].ms > gem.ms) {
                late = std::min(slop, std::max((gems[j].ms - gem.ms) / 2.0f, floor));
                break;
            }
        }
        if (q - gem.ms <= late) return i;
    }
    return -1;
}

// Between the game's nearest note and Pick's: on drums and Pro Keys (`pad` 0 or
// more) Pick's, which is on the pad hit. Elsewhere Pick's only when it's an
// earlier note still open; a later one stays the game's, since the nearest note
// being one just played is how the game lets a strum after a hammer-on go.
inline int Choose(int nearest, int picked, int pad) {
    if (picked < 0) return nearest;
    if (pad >= 0) return picked;
    return picked < nearest ? picked : nearest;
}

}  // namespace band3::casual_timing
