// Checks the pixels of band3's window capture (src/Test/window_capture.h):
// Windows' bottom-up or top-down BGRA rows as the harness's RGBA, R in the low
// byte, opaque.

#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "src/Test/window_capture_pixels.h"

using band3::test::AllBlack;
using band3::test::RgbaFromBgra;

TEST_CASE("a window capture with nothing composed is all black, and says so") {
    // what PrintWindow returns over a disconnected RDP session: opaque black
    CHECK(AllBlack({0xFF000000u, 0xFF000000u, 0xFF000000u}));
    CHECK(AllBlack({}));
    // one pixel with any colour is a picture
    CHECK_FALSE(AllBlack({0xFF000000u, 0xFF000001u}));
    CHECK_FALSE(AllBlack({0xFF010000u}));
}

TEST_CASE("window capture's BGRA rows as RGBA") {
    // 2x2, rows padded to 12 bytes; B G R A
    const std::vector<uint8_t> bgra = {
        1, 2, 3, 0,   4, 5, 6, 0,   9, 9, 9, 9,  // row 0, then padding
        7, 8, 9, 0,   10, 11, 12, 0, 9, 9, 9, 9,
    };
    const std::vector<uint32_t> top_down = RgbaFromBgra(bgra.data(), 2, 2, 12, false);
    REQUIRE(top_down.size() == 4);
    CHECK(top_down[0] == 0xFF010203u);  // B=1 G=2 R=3: A B G R from the high byte down
    CHECK(top_down[1] == 0xFF040506u);
    CHECK(top_down[2] == 0xFF070809u);
    CHECK(top_down[3] == 0xFF0A0B0Cu);
    // a bottom-up bitmap's first row is the picture's last
    const std::vector<uint32_t> bottom_up = RgbaFromBgra(bgra.data(), 2, 2, 12, true);
    CHECK(bottom_up[0] == 0xFF070809u);
    CHECK(bottom_up[2] == 0xFF010203u);
    CHECK(RgbaFromBgra(bgra.data(), 0, 2, 12, false).empty());
}
