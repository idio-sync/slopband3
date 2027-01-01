#include "song_state.h"
#include <atomic>

namespace band3::input {

namespace {

std::atomic<bool> g_on_screen{false};
std::atomic<bool> g_paused{false};
std::atomic<uint32_t> g_in_band{0};
std::atomic<uint32_t> g_two_lanes{0};
std::atomic<int> g_blitz{-1};
std::atomic<int> g_part_steps{0};

}

void SetSongOnScreen(bool on_screen) { g_on_screen.store(on_screen, std::memory_order_relaxed); }

void SetSongPaused(bool paused) { g_paused.store(paused, std::memory_order_relaxed); }

bool SongBeingPlayed() {
    return g_on_screen.load(std::memory_order_relaxed) && !g_paused.load(std::memory_order_relaxed);
}

void SetPlayersInBand(uint32_t players) { g_in_band.store(players, std::memory_order_relaxed); }

uint32_t PlayersInBand() { return g_in_band.load(std::memory_order_relaxed); }

bool PlayerInBand(uint32_t player) { return player < 4 && (PlayersInBand() >> player & 1u); }

void SetTwoLanePads(uint32_t players) { g_two_lanes.store(players, std::memory_order_relaxed); }

bool TwoLanePad(uint32_t player) {
    return player < 4 && (g_two_lanes.load(std::memory_order_relaxed) >> player & 1u);
}

void SetBlitzPad(int player) {
    g_blitz.store(player, std::memory_order_relaxed);
    g_part_steps.store(0, std::memory_order_relaxed);
}

bool BlitzPad(uint32_t player) {
    return player < 4 && g_blitz.load(std::memory_order_relaxed) == static_cast<int>(player);
}

void AddPartSteps(int steps) { g_part_steps.fetch_add(steps, std::memory_order_relaxed); }

int TakePartSteps() { return g_part_steps.exchange(0, std::memory_order_relaxed); }

midi_keys::Mode CurrentKeysMode() {
    return SongBeingPlayed() ? midi_keys::Mode::kPlaying : midi_keys::Mode::kMenus;
}

}
