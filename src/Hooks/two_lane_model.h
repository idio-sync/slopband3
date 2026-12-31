#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include "src/Input/gamepad_guitar.h"

// Two lanes (gamepad_two_lanes): a five-lane guitar or bass chart made one for
// a gamepad's two thumbs, as Rock Band Blitz plays. Apart from the hooks
// (src/Hooks/two_lanes.cpp) so it can be tested; nothing here needs the game.
//
// Every note stays, at its own time and length; only its lanes change. A chord
// is both lanes. A single note goes left or right by where the tune goes:
// - the same note as the one before stays in its lane;
// - a different one soon after changes lanes, so runs and trills alternate
//   thumbs whichever way they go;
// - one with more time goes right when it's higher, left when it's lower;
// - the first note after a rest or a chord starts on the side that lets the
//   next different note cross over.

namespace band3::two_lanes {

// the lanes, as GameGem has them (bit 0 green): red and blue, either side of
// the highway's middle
constexpr uint32_t kLeft = 1u << input::kLeftLaneFret;
constexpr uint32_t kRight = 1u << input::kRightLaneFret;
constexpr uint32_t kBoth = kLeft | kRight;

// notes closer than this alternate: a thumb repeating at an eighth note's pace
// at 130 bpm is comfortable, much faster isn't
constexpr float kFastMs = 230.0f;
// notes further apart than this start afresh
constexpr float kRestMs = 1200.0f;

struct Note {
    float ms = 0;
    uint32_t slots = 0;  // a bit per lane, green first
    bool open = false;   // an open note (open_tap_model.h), a green one to the game
};

// each note's lanes, in the notes' order; one with none keeps none
inline std::vector<uint32_t> Reduce(std::span<const Note> notes) {
    const auto single = [](const Note& n) { return std::popcount(n.slots) == 1; };
    // how high a single note is: an open one is below green
    const auto pitch = [](const Note& n) { return n.open ? -1 : std::countr_zero(n.slots); };
    const auto rest = [](const Note& from, const Note& to) { return to.ms - from.ms > kRestMs; };
    // the side a phrase starting at note i starts on
    const auto start = [&](size_t i) {
        for (size_t n = i + 1; n < notes.size() && single(notes[n]); n++) {
            if (rest(notes[n - 1], notes[n])) break;
            if (pitch(notes[n]) != pitch(notes[i])) {
                return pitch(notes[n]) > pitch(notes[i]) ? kLeft : kRight;
            }
        }
        return pitch(notes[i]) <= 2 ? kLeft : kRight;
    };

    std::vector<uint32_t> out;
    out.reserve(notes.size());
    for (size_t i = 0; i < notes.size(); i++) {
        const Note& note = notes[i];
        if (!single(note)) {
            out.push_back(note.slots ? kBoth : 0);
            continue;
        }
        if (i == 0 || !single(notes[i - 1]) || rest(notes[i - 1], note)) {
            out.push_back(start(i));
            continue;
        }
        const int step = pitch(note) - pitch(notes[i - 1]);
        const uint32_t last = out.back();
        if (step == 0) {
            out.push_back(last);
        } else if (note.ms - notes[i - 1].ms < kFastMs) {
            out.push_back(last ^ kBoth);
        } else {
            out.push_back(step > 0 ? kRight : kLeft);
        }
    }
    return out;
}

// SongParser takes a gem this close to a roll's marker as the roll's first
constexpr int kRollSlackTicks = 10;

// The note a tremolo roll covering `tick` is made of, of `count` notes in
// order, note i's tick `tick_of(i)`: the last to start by then. A roll is one
// note or chord over and over, so any of its notes has its lanes. -1 without
// notes.
template <typename TickOf>
int RollNote(int count, TickOf tick_of, int tick) {
    int low = 0, high = count;  // the first note past `tick`
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (tick_of(mid) <= tick + kRollSlackTicks) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    if (count <= 0) return -1;
    return low > 0 ? low - 1 : 0;
}

}  // namespace band3::two_lanes
