#include "src/Video/music_video_icon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#include "src/Net/album_art.h"

namespace band3::video {

namespace {

constexpr int kSide = 64;
// RndBitmap's header (album_art.cpp reads the same): version, bits per pixel,
// encoding, mipmaps, width, height, bytes per line
constexpr size_t kHeaderSize = 32;
constexpr uint8_t kDxt5Bpp = 8;
constexpr uint32_t kDxt5 = 24;
// the game's own small DXT textures end with this much more, which it doesn't
// read; kept the same
constexpr size_t kTrailer = 128;
constexpr int kSamples = 4;  // per side, per pixel

// the screen: a rounded rectangle
constexpr float kLeft = 3, kTop = 11, kRight = 61, kBottom = 53, kRadius = 9;
// the play triangle cut out of it
constexpr float kTriLeft = 25, kTriTop = 21, kTriBottom = 43, kTriTip = 44;

bool InScreen(float x, float y) {
    if (x < kLeft || x > kRight || y < kTop || y > kBottom) return false;
    const float cx = std::clamp(x, kLeft + kRadius, kRight - kRadius);
    const float cy = std::clamp(y, kTop + kRadius, kBottom - kRadius);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= kRadius * kRadius;
}

bool InTriangle(float x, float y) {
    if (x < kTriLeft || x > kTriTip) return false;
    const float mid = (kTriTop + kTriBottom) / 2;
    const float half = (kTriBottom - kTriTop) / 2 * (kTriTip - x) / (kTriTip - kTriLeft);
    return std::abs(y - mid) <= half;
}

// the icon's opacity at each pixel, 0 to 255
std::array<uint8_t, kSide * kSide> Coverage() {
    std::array<uint8_t, kSide * kSide> alpha{};
    for (int y = 0; y < kSide; y++) {
        for (int x = 0; x < kSide; x++) {
            int in = 0;
            for (int sy = 0; sy < kSamples; sy++) {
                for (int sx = 0; sx < kSamples; sx++) {
                    const float px = x + (sx + 0.5f) / kSamples, py = y + (sy + 0.5f) / kSamples;
                    if (InScreen(px, py) && !InTriangle(px, py)) in++;
                }
            }
            alpha[y * kSide + x] = static_cast<uint8_t>(in * 255 / (kSamples * kSamples));
        }
    }
    return alpha;
}

// a DXT5 block of white at these 16 opacities, as the Xbox keeps it: each
// 16-bit word byte-swapped
std::array<uint8_t, 16> WhiteBlock(const std::array<uint8_t, 16>& alpha) {
    // alpha 255 and 0 at the ends: index 0 is 255, 1 is 0, 2 to 7 between
    std::array<uint8_t, 16> block{255, 0};
    uint64_t indices = 0;
    for (int i = 0; i < 16; i++) {
        const int step = (255 - alpha[i] + 18) / 36;  // 0 (255) to 7 (0), in sevenths
        const uint64_t index = step == 0 ? 0 : step == 7 ? 1 : static_cast<uint64_t>(step + 1);
        indices |= index << (3 * i);
    }
    for (int i = 0; i < 6; i++) block[2 + i] = static_cast<uint8_t>(indices >> (8 * i));
    // both colours white, every pixel the first
    for (int i = 8; i < 12; i++) block[i] = 0xFF;
    for (size_t i = 0; i < block.size(); i += 2) std::swap(block[i], block[i + 1]);
    return block;
}

}

std::string MusicVideoIconBitmap() {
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

    const auto alpha = Coverage();
    for (int by = 0; by < kSide / 4; by++) {
        for (int bx = 0; bx < kSide / 4; bx++) {
            std::array<uint8_t, 16> pixels;
            for (int i = 0; i < 16; i++) pixels[i] = alpha[(by * 4 + i / 4) * kSide + bx * 4 + i % 4];
            const auto block = WhiteBlock(pixels);
            file.append(reinterpret_cast<const char*>(block.data()), block.size());
        }
    }
    file.append(kTrailer, '\0');
    return file;
}

bool WriteMusicVideoIcon(const std::filesystem::path& writes_folder) {
    const std::filesystem::path path =
        writes_folder / std::filesystem::path(http::XboxBitmapPath(kMusicVideoIconPath));
    const std::string icon = MusicVideoIconBitmap();
    {
        std::ifstream in(path, std::ios::binary);
        if (in && std::string(std::istreambuf_iterator<char>(in), {}) == icon) return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(icon.data(), static_cast<std::streamsize>(icon.size()));
    return static_cast<bool>(out);
}

}
