#pragma once

#include <algorithm>
#include <cstdint>

namespace band3 {

// Where the entry at `index` of a guest vector of pointers is now, for a loop
// that steps 4 bytes past it and stops at `end`. With the vector cut shorter
// than that, its last entry (or, empty, the one before `begin`), so the loop
// stops.
constexpr uint32_t ScreenListEntry(uint32_t begin, uint32_t end, uint32_t index) {
    const uint32_t count = (end - begin) / 4;
    return begin + std::min(index + 1, count) * 4 - 4;
}

}  // namespace band3
