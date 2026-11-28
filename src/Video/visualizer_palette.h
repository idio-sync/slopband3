#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

// The music visualizer's colours (visualizer.h), taken from a song's album
// art: its strongest hues, lifted so they glow, and a dark ground under them.
// A song without art gets hues of its own from its shortname, the same each
// time. Nothing here needs the game.

namespace band3::visualizer {

struct Rgb {
    float r = 0, g = 0, b = 0;  // 0..1
};

Rgb Mix(const Rgb& a, const Rgb& b, float t);
Rgb Scale(const Rgb& c, float k);
// hue 0..1 around, saturation and value 0..1
Rgb FromHsv(float h, float s, float v);
void ToHsv(const Rgb& c, float& h, float& s, float& v);

struct Palette {
    std::array<Rgb, 4> colors;  // the strongest first
    Rgb dark;                    // the ground, dim
};

// From `rgba` (width x height pixels, 4 bytes each): up to four hues apart
// by at least 30 degrees, weighted by how much of the picture is that
// colour and how vivid it is; one with no colour (black and white art) gets
// hues around the shortname's. Each lifted to at least a glow.
Palette PaletteFromImage(const uint8_t* rgba, int width, int height, std::string_view shortname);

// four hues spread from one picked by the shortname
Palette PaletteFor(std::string_view shortname);

// A picture shrunk to `size` x `size` (a square, as album art is), RGB floats
// row by row, for the album art style; empty from nothing
struct Picture {
    int size = 0;
    std::vector<Rgb> pixels;
    const Rgb& At(int x, int y) const { return pixels[size_t(y) * size_t(size) + size_t(x)]; }
};
Picture ShrinkPicture(const uint8_t* rgba, int width, int height, int size);

// The album art look's levels: the picture's range stretched to black and
// white (its darkest and brightest 2% left out; the black point only from
// near black, so a pale cover is never darkened), then, for a dark cover, its
// mid-tones lifted (a gamma, which keeps black black and white white) until
// its average reaches the look's. A bright cover only gets the stretch; a
// one-colour one only the lift.
void LevelPicture(Picture& picture);

}
