#include "src/Hooks/open_flash_texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#include "src/Net/album_art.h"

namespace band3::open_tap {

namespace {

constexpr int kSide = 64;
// RndBitmap's header (music_video_icon.cpp writes the same): version, bits per
// pixel, encoding, mipmaps, width, height, bytes per line
constexpr size_t kHeaderSize = 32;
constexpr uint8_t kDxt5Bpp = 8;
constexpr uint32_t kDxt5 = 24;
constexpr size_t kTrailer = 128;

// kick_flash.tex's bar of light, measured: a white core along the middle row
// from x 17 to 46, a soft edge around it and a faint glow further out, the
// brightness falling with the distance from that line
constexpr float kLeft = 17, kRight = 46, kMiddle = 31.5f;
constexpr float kCore = 190, kCoreWidth = 9.5f;  // a Gaussian
constexpr float kGlow = 75, kGlowWidth = 14;     // an exponential

uint8_t Brightness(float x, float y) {
    const float dx = x < kLeft ? kLeft - x : x > kRight ? x - kRight : 0.0f;
    const float d = std::sqrt(dx * dx + (y - kMiddle) * (y - kMiddle));
    const float core = kCore * std::exp(-(d / kCoreWidth) * (d / kCoreWidth));
    const float glow = kGlow * std::exp(-d / kGlowWidth);
    // the texture's edges dark, as the original's are
    const float edge = std::min({x, y, kSide - x, kSide - y});
    const float fade = std::clamp(edge / 3.0f, 0.0f, 1.0f);
    return static_cast<uint8_t>(std::clamp((core + glow) * fade, 0.0f, 255.0f));
}

// a DXT5 block of white at these 16 opacities, its two alpha ends the block's
// own brightest and darkest, as the Xbox keeps it: each 16-bit word byte-swapped
std::array<uint8_t, 16> WhiteBlock(const std::array<uint8_t, 16>& alpha) {
    const uint8_t hi = *std::max_element(alpha.begin(), alpha.end());
    const uint8_t lo = *std::min_element(alpha.begin(), alpha.end());
    std::array<uint8_t, 16> block{hi, lo};
    uint64_t indices = 0;
    if (hi > lo) {
        // index 0 is hi, 1 is lo, 2 to 7 between them in sevenths from hi
        for (int i = 0; i < 16; i++) {
            const int step = static_cast<int>(std::lround(7.0 * (hi - alpha[i]) / (hi - lo)));
            const uint64_t index = step == 0 ? 0 : step == 7 ? 1 : static_cast<uint64_t>(step + 1);
            indices |= index << (3 * i);
        }
    }
    for (int i = 0; i < 6; i++) block[2 + i] = static_cast<uint8_t>(indices >> (8 * i));
    // both colours white, every pixel the first
    for (int i = 8; i < 12; i++) block[i] = 0xFF;
    for (size_t i = 0; i < block.size(); i += 2) std::swap(block[i], block[i + 1]);
    return block;
}

}

std::string OpenFlashBitmap() {
    std::string file(kHeaderSize, '\0');
    file[0] = 1;
    file[1] = static_cast<char>(kDxt5Bpp);
    file[2] = static_cast<char>(kDxt5);
    file[7] = static_cast<char>(kSide & 0xFF);
    file[8] = static_cast<char>(kSide >> 8);
    file[9] = static_cast<char>(kSide & 0xFF);
    file[10] = static_cast<char>(kSide >> 8);
    const int bpl = kSide * kDxt5Bpp / 8;
    file[11] = static_cast<char>(bpl & 0xFF);
    file[12] = static_cast<char>(bpl >> 8);

    for (int by = 0; by < kSide / 4; by++) {
        for (int bx = 0; bx < kSide / 4; bx++) {
            std::array<uint8_t, 16> pixels;
            for (int i = 0; i < 16; i++)
                pixels[i] = Brightness(bx * 4 + i % 4 + 0.5f, by * 4 + i / 4 + 0.5f);
            const auto block = WhiteBlock(pixels);
            file.append(reinterpret_cast<const char*>(block.data()), block.size());
        }
    }
    file.append(kTrailer, '\0');
    return file;
}

bool WriteOpenFlash(const std::filesystem::path& writes_folder) {
    const std::filesystem::path path =
        writes_folder / std::filesystem::path(http::XboxBitmapPath(kOpenFlashPath));
    const std::string bitmap = OpenFlashBitmap();
    {
        std::ifstream in(path, std::ios::binary);
        if (in && std::string(std::istreambuf_iterator<char>(in), {}) == bitmap) return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bitmap.data(), static_cast<std::streamsize>(bitmap.size()));
    return static_cast<bool>(out);
}

}
