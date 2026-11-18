#include "window_capture_pixels.h"

namespace band3::test {

std::vector<uint32_t> RgbaFromBgra(const uint8_t* bgra, uint32_t width, uint32_t height, uint32_t stride,
                                   bool bottom_up) {
    std::vector<uint32_t> rgba;
    if (!bgra || !width || !height) return rgba;
    rgba.resize(size_t(width) * height);
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t* row = bgra + size_t(bottom_up ? height - 1 - y : y) * stride;
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* p = row + size_t(x) * 4;
            rgba[size_t(y) * width + x] = uint32_t(p[2]) | (uint32_t(p[1]) << 8) | (uint32_t(p[0]) << 16) | 0xFF000000u;
        }
    }
    return rgba;
}

}  // namespace band3::test
