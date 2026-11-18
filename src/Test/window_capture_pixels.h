#pragma once
// The pixels of band3's window capture (window_capture.h), apart from Windows
// so the unit tests check them.

#include <cstdint>
#include <vector>

namespace band3::test {

// `width` x `height` BGRA pixels in rows `stride` bytes apart (`bottom_up`:
// the first row is the picture's last, as a DIB with a positive height has
// it) as the harness's RGBA, R in the low byte, opaque. Empty for no pixels.
std::vector<uint32_t> RgbaFromBgra(const uint8_t* bgra, uint32_t width, uint32_t height, uint32_t stride,
                                   bool bottom_up);

// whether every pixel's colour is black (alpha aside): what PrintWindow gives
// when nothing is composed (a disconnected RDP session), refused rather than
// saved as a picture
inline bool AllBlack(const std::vector<uint32_t>& rgba) {
    for (const uint32_t p : rgba) {
        if (p & 0x00FFFFFFu) return false;
    }
    return true;
}

}  // namespace band3::test
