// when a player last pressed something
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>

// For work that freezes the picture for a moment, so it can wait until nobody
// is moving through a menu. src/Hooks/input_lock.cpp sets it as the game reads
// the controllers: a button held counts, and the left stick pushed up or down,
// as both keep a list scrolling. Any thread.

namespace band3::input {

inline std::atomic<std::chrono::steady_clock::rep> g_last_press{0};

inline void NotePress(uint16_t buttons, int16_t stick_y) {
    if (!buttons && stick_y > -0x4000 && stick_y < 0x4000) return;
    g_last_press.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

// the epoch when nobody has yet
inline std::chrono::steady_clock::time_point LastPress() {
    return std::chrono::steady_clock::time_point(
        std::chrono::steady_clock::duration(g_last_press.load(std::memory_order_relaxed)));
}

}  // namespace band3::input
