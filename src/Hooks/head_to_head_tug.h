#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <vector>

// Tug of War's turns, apart from the hooks (src/Hooks/head_to_head.cpp)
// so they can be tested. Design: docs/superpowers/specs/2026-11-18-head-to-head-design.md.
//
// The song is split into turns that alternate between the two players, by tick
// (the song's MIDI ticks, as its notes and practice sections have them). A turn
// runs from its start to the next turn's; the first takes in anything before it,
// the last anything after. Each player's chart keeps the notes of their own turns.
//
// Players are 0 and 1: 0 the part's own track (in a Head to Head song, the player
// the game hands it to first), 1 its clone.

namespace band3::head_to_head::tug {

// fewer notes than this and a turn joins the next (the last one, the one before)
inline constexpr int kMinTurnNotes = 8;

// Where turns start. owner is 0 or 1 for a head-to-head marker (notes 105 and
// 106: player 1's and player 2's sections), -1 for a practice section, whose
// turns alternate.
struct Boundary {
    int tick = 0;
    int owner = -1;
};

struct Turn {
    int start = INT_MIN;  // the first takes in everything before it
    int end = INT_MAX;    // the next turn's start; the last runs on
    int owner = 0;
};

// notes in [start, end) of a sorted list of note ticks
inline int NotesIn(const std::vector<int>& ticks, int start, int end) {
    const auto from = std::lower_bound(ticks.begin(), ticks.end(), start);
    const auto to = std::lower_bound(ticks.begin(), ticks.end(), end);
    return static_cast<int>(to - from);
}

namespace detail {

// turns from boundaries, one per boundary (sorted, the same tick once)
inline std::vector<Turn> RawTurns(std::vector<Boundary> boundaries) {
    std::stable_sort(boundaries.begin(), boundaries.end(),
                     [](const Boundary& a, const Boundary& b) { return a.tick < b.tick; });
    std::vector<Turn> turns;
    for (const Boundary& b : boundaries) {
        if (!turns.empty() && turns.back().start == b.tick) {
            turns.back().owner = b.owner;  // the later of two at one tick
            continue;
        }
        if (!turns.empty()) turns.back().end = b.tick;
        turns.push_back({b.tick, INT_MAX, b.owner});
    }
    if (!turns.empty()) turns.front().start = INT_MIN;
    return turns;
}

// a turn with too few notes (`notes` counts them) joins the next one, the last
// one the one before
template <typename Notes>
void MergeShort(std::vector<Turn>& turns, Notes notes) {
    for (size_t i = 0; i < turns.size() && turns.size() > 1;) {
        if (notes(turns[i]) >= kMinTurnNotes) {
            i++;
            continue;
        }
        if (i + 1 < turns.size()) {
            turns[i + 1].start = turns[i].start;
        } else {
            turns[i - 1].end = turns[i].end;
        }
        turns.erase(turns.begin() + static_cast<std::ptrdiff_t>(i));
        if (i == turns.size()) i--;  // the last joined the one before: count it again
    }
}

// neighbours with one owner become one turn
inline void MergeSameOwner(std::vector<Turn>& turns) {
    for (size_t i = 1; i < turns.size();) {
        if (turns[i].owner == turns[i - 1].owner) {
            turns[i - 1].end = turns[i].end;
            turns.erase(turns.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            i++;
        }
    }
}

}  // namespace detail

// The turns of a song, from its head-to-head markers when it has both players'
// (ticks[p] being each player's notes, sorted, before any are removed), else
// from its practice sections. Markers: a turn whose owner has too few notes in
// it joins the next, and neighbours with one owner are one turn. Sections: one
// with too few notes for either player joins the next, then turns alternate
// from player 0. Empty when there's nothing to split by (a song with no
// sections and no markers).
inline std::vector<Turn> PlanTurns(const std::vector<Boundary>& markers,
                                   const std::vector<Boundary>& sections,
                                   const std::array<std::vector<int>, 2>& ticks) {
    bool has[2] = {false, false};
    for (const Boundary& b : markers) {
        if (b.owner == 0 || b.owner == 1) has[b.owner] = true;
    }
    std::vector<Turn> turns;
    if (has[0] && has[1]) {
        turns = detail::RawTurns(markers);
        detail::MergeSameOwner(turns);
        detail::MergeShort(turns, [&](const Turn& t) {
            return NotesIn(ticks[t.owner], t.start, t.end);
        });
        detail::MergeSameOwner(turns);
    } else {
        std::vector<Boundary> starts;
        for (const Boundary& b : sections) starts.push_back({b.tick, -1});
        turns = detail::RawTurns(starts);
        detail::MergeShort(turns, [&](const Turn& t) {
            return std::min(NotesIn(ticks[0], t.start, t.end), NotesIn(ticks[1], t.start, t.end));
        });
        for (size_t i = 0; i < turns.size(); i++) turns[i].owner = static_cast<int>(i % 2);
    }
    if (turns.size() < 2) turns.clear();  // one turn is no tug
    return turns;
}

// whose turn a note at `tick` is in
inline int OwnerAt(const std::vector<Turn>& turns, int tick) {
    for (const Turn& t : turns) {
        if (tick >= t.start && tick < t.end) return t.owner;
    }
    return turns.empty() ? 0 : turns.back().owner;
}

}  // namespace band3::head_to_head::tug
