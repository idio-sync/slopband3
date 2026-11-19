#pragma once

#include <cstddef>
#include <cstdint>

#include "gamma_ramp.h"

// The display gamma ramp as the guest's D3D hands it to the GPU:
// D3D__SetRawGammaRamp(device, raw) (0x82868848) writes DC_LUT_RW_MODE 0 (the
// table), then each of the 256 entries as DC_LUT_30_COLOR, red << 20 |
// green << 10 | blue, each the raw value's top 10 bits. `raw` is red[256],
// green[256], blue[256] of big-endian 16-bit values (D3DDevice_SetGammaRamp
// makes it from the game's ramp). band3 reads it there so captures under the
// SDK's emulated GPU, whose registers it can't read, get the ramp too.

namespace band3::render {

inline constexpr size_t kRawGammaRampBytes = 3 * 256 * 2;

inline GammaRamp RawGammaRampTable(const uint8_t* raw) {
    auto top10 = [raw](int channel, uint32_t v) {
        const uint8_t* p = raw + (size_t(channel) * 256 + v) * 2;
        return (uint32_t(p[0]) << 8 | p[1]) >> 6;
    };
    GammaRamp g;
    g.mode = GammaRamp::kTable;
    for (uint32_t v = 0; v < 256; v++) {
        g.table[v] = top10(0, v) << 20 | top10(1, v) << 10 | top10(2, v);
    }
    return g;
}

}  // namespace band3::render
