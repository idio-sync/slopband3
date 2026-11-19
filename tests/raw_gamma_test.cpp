// Checks the display gamma ramp read from the guest's D3D__SetRawGammaRamp
// call (src/Render/raw_gamma.h), which captures under the SDK's emulated GPU
// use where band3's sync GPU isn't there to see the registers.

#include <doctest/doctest.h>
#include <cstdint>
#include <vector>
#include "src/Render/gamma_ramp.h"
#include "src/Render/raw_gamma.h"

using namespace band3::render;

namespace {

// the raw ramp as the guest holds it: red[256], green[256], blue[256], each a
// big-endian 16-bit value
std::vector<uint8_t> Raw(uint16_t (*value)(int channel, uint32_t v)) {
    std::vector<uint8_t> raw(kRawGammaRampBytes);
    for (int c = 0; c < 3; c++) {
        for (uint32_t v = 0; v < 256; v++) {
            const uint16_t x = value(c, v);
            raw[(c * 256 + v) * 2] = uint8_t(x >> 8);
            raw[(c * 256 + v) * 2 + 1] = uint8_t(x);
        }
    }
    return raw;
}

}

TEST_CASE("the raw ramp's 16-bit values become the table's 10-bit entries, as D3D writes them") {
    const std::vector<uint8_t> raw = Raw([](int c, uint32_t v) -> uint16_t {
        if (c == 0) return uint16_t(v * 257);
        if (c == 1) return uint16_t(0xFFFF - v * 257);
        return uint16_t(0x1234 + v);
    });
    const GammaRamp g = RawGammaRampTable(raw.data());
    CHECK(g.mode == GammaRamp::kTable);
    for (uint32_t v : {0u, 1u, 100u, 255u}) {
        CAPTURE(v);
        CHECK(TableChannel(g.table[v], 0) == (v * 257) >> 6);
        CHECK(TableChannel(g.table[v], 1) == (0xFFFF - v * 257) >> 6);
        CHECK(TableChannel(g.table[v], 2) == (0x1234 + v) >> 6);
        CHECK((g.table[v] >> 30) == 0);
    }
}

TEST_CASE("a linear raw ramp is the identity on screen") {
    const std::vector<uint8_t> raw =
        Raw([](int, uint32_t v) -> uint16_t { return uint16_t((v * 0x3FF / 0xFF) << 6); });
    const GammaRamp g = RawGammaRampTable(raw.data());
    CHECK(g.mode == GammaRamp::kTable);
    uint8_t lut[3][256];
    GammaLut(g, lut);
    CHECK(IsIdentity(lut));
}
