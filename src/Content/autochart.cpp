#include "src/Content/autochart.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#include "src/Net/album_art.h"

namespace band3::content::autochart {

namespace {

constexpr int kSide = 64;
// RndBitmap's header (music_video_icon.cpp writes the same): version, bits per
// pixel, encoding, mipmaps, width, height, bytes per line
constexpr size_t kHeaderSize = 32;
constexpr uint8_t kDxt5Bpp = 8;
constexpr uint32_t kDxt5 = 24;
constexpr size_t kTrailer = 128;
constexpr int kSamples = 4;  // per side, per pixel

struct Color {
    float r = 0, g = 0, b = 0;
};

// a rounded rectangle; a circle is one whose radius is half its sides
struct Shape {
    float left, top, right, bottom, radius;
    Color color;

    bool Has(float x, float y) const {
        if (x < left || x > right || y < top || y > bottom) return false;
        const float cx = std::clamp(x, left + radius, right - radius);
        const float cy = std::clamp(y, top + radius, bottom - radius);
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
    }
};

constexpr Color kOutline{38, 50, 56}, kMetal{144, 175, 190}, kShine{190, 212, 222}, kRed{239, 71, 58},
    kEye{255, 255, 255}, kPupil{2, 136, 209}, kTeeth{236, 239, 241};

// the robot emoji's face, each shape over the ones before it
constexpr Shape kRobot[] = {
    // antenna
    {29, 8, 35, 20, 0, kOutline},
    {25, 1, 39, 15, 7, kOutline},
    {27, 3, 37, 13, 5, kRed},
    // ears
    {1, 27, 14, 47, 4, kOutline},
    {3, 29, 14, 45, 2, kRed},
    {50, 27, 63, 47, 4, kOutline},
    {50, 29, 61, 45, 2, kRed},
    // head, lit from above
    {8, 15, 56, 62, 10, kOutline},
    {10, 17, 54, 60, 8, kMetal},
    {15, 19, 49, 23, 2, kShine},
    // eyes
    {14, 25, 30, 41, 8, kOutline},
    {16, 27, 28, 39, 6, kEye},
    {19, 30, 25, 36, 3, kPupil},
    {34, 25, 50, 41, 8, kOutline},
    {36, 27, 48, 39, 6, kEye},
    {39, 30, 45, 36, 3, kPupil},
    // mouth, a grille
    {16, 45, 48, 56, 3, kOutline},
    {18, 47, 24, 54, 1, kTeeth},
    {26, 47, 31, 54, 1, kTeeth},
    {33, 47, 38, 54, 1, kTeeth},
    {40, 47, 46, 54, 1, kTeeth},
};

struct Pixel {
    Color color;  // of the part that's covered
    uint8_t alpha = 0;
};

Pixel PixelAt(int x, int y) {
    Color sum;
    int in = 0;
    for (int s = 0; s < kSamples * kSamples; s++) {
        const float px = x + (s % kSamples + 0.5f) / kSamples, py = y + (s / kSamples + 0.5f) / kSamples;
        const auto top = std::find_if(std::rbegin(kRobot), std::rend(kRobot),
                                      [&](const Shape& shape) { return shape.Has(px, py); });
        if (top == std::rend(kRobot)) continue;
        sum.r += top->color.r;
        sum.g += top->color.g;
        sum.b += top->color.b;
        in++;
    }
    if (!in) return {};
    return {{sum.r / in, sum.g / in, sum.b / in}, static_cast<uint8_t>(in * 255 / (kSamples * kSamples))};
}

float Distance(const Color& a, const Color& b) {
    return (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b);
}

uint16_t To565(const Color& c) {
    return static_cast<uint16_t>(std::lround(c.r * 31 / 255) << 11 | std::lround(c.g * 63 / 255) << 5 |
                                 std::lround(c.b * 31 / 255));
}

Color From565(uint16_t c) {
    return {(c >> 11) * 255.0f / 31, (c >> 5 & 63) * 255.0f / 63, (c & 31) * 255.0f / 31};
}

// a DXT5 block of these 16 pixels, as the Xbox keeps it: each 16-bit word byte-swapped
std::array<uint8_t, 16> Block(const std::array<Pixel, 16>& pixels) {
    // alpha 255 and 0 at the ends: index 0 is 255, 1 is 0, 2 to 7 between
    std::array<uint8_t, 16> block{255, 0};
    uint64_t alphas = 0;
    for (int i = 0; i < 16; i++) {
        const int step = (255 - pixels[i].alpha + 18) / 36;  // 0 (255) to 7 (0), in sevenths
        const uint64_t index = step == 0 ? 0 : step == 7 ? 1 : static_cast<uint64_t>(step + 1);
        alphas |= index << (3 * i);
    }
    for (int i = 0; i < 6; i++) block[2 + i] = static_cast<uint8_t>(alphas >> (8 * i));

    // the two colours furthest apart, and two between them
    Color ends[2];
    float furthest = -1;
    for (const Pixel& a : pixels) {
        for (const Pixel& b : pixels) {
            if (!a.alpha || !b.alpha || Distance(a.color, b.color) <= furthest) continue;
            furthest = Distance(a.color, b.color);
            ends[0] = a.color;
            ends[1] = b.color;
        }
    }
    uint16_t c0 = To565(ends[0]), c1 = To565(ends[1]);
    if (c0 < c1) std::swap(c0, c1);
    const Color first = From565(c0), last = From565(c1);
    const auto between = [&](float t) {
        return Color{first.r + (last.r - first.r) * t, first.g + (last.g - first.g) * t,
                     first.b + (last.b - first.b) * t};
    };
    const Color palette[4] = {first, last, between(1 / 3.0f), between(2 / 3.0f)};
    uint32_t colors = 0;
    for (int i = 0; i < 16; i++) {
        if (!pixels[i].alpha) continue;
        const auto nearest = std::min_element(std::begin(palette), std::end(palette), [&](const Color& a, const Color& b) {
            return Distance(a, pixels[i].color) < Distance(b, pixels[i].color);
        });
        colors |= static_cast<uint32_t>(nearest - std::begin(palette)) << (2 * i);
    }
    block[8] = static_cast<uint8_t>(c0);
    block[9] = static_cast<uint8_t>(c0 >> 8);
    block[10] = static_cast<uint8_t>(c1);
    block[11] = static_cast<uint8_t>(c1 >> 8);
    for (int i = 0; i < 4; i++) block[12 + i] = static_cast<uint8_t>(colors >> (8 * i));
    for (size_t i = 0; i < block.size(); i += 2) std::swap(block[i], block[i + 1]);
    return block;
}

std::string_view Trim(std::string_view text) {
    const size_t start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos) return {};
    return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}

bool SameText(std::string_view a, std::string_view lower) {
    return std::equal(a.begin(), a.end(), lower.begin(), lower.end(),
                      [](char x, char y) { return (x >= 'A' && x <= 'Z' ? x + ('a' - 'A') : x) == y; });
}

}

bool CreditsAutochart(std::string_view charter) {
    while (true) {
        const size_t end = charter.find(';');
        const std::string_view credit = Trim(charter.substr(0, end));
        if (SameText(credit, "autochart") || SameText(credit, "autochart (ai-generated)")) return true;
        if (end == std::string_view::npos) return false;
        charter.remove_prefix(end + 1);
    }
}

std::string IconBitmap() {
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
            std::array<Pixel, 16> pixels;
            for (int i = 0; i < 16; i++) pixels[i] = PixelAt(bx * 4 + i % 4, by * 4 + i / 4);
            const auto block = Block(pixels);
            file.append(reinterpret_cast<const char*>(block.data()), block.size());
        }
    }
    file.append(kTrailer, '\0');
    return file;
}

bool WriteIcon(const std::filesystem::path& writes_folder) {
    const std::filesystem::path path = writes_folder / std::filesystem::path(http::XboxBitmapPath(kIconPath));
    const std::string icon = IconBitmap();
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
