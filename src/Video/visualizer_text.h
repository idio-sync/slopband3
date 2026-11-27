#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "src/Video/visualizer_palette.h"

// Text for the music visualizer's lyrics style (visualizer_styles.h): a
// TrueType font (band3's Montserrat) baked once at one size for Latin-1, as
// Rock Band's lyrics are, and drawn at any scale into an RGB picture. Other
// characters show as a space. Nothing here needs the game.

namespace band3::visualizer {

class TextFont {
public:
    // bakes the font at `pixel_height`; false if it isn't a font stb_truetype reads
    bool Load(std::span<const uint8_t> ttf, float pixel_height);
    bool Loaded() const { return !atlas_.empty(); }

    // the bake's line height, ascent above the baseline, in pixels at scale 1
    float Height() const { return height_; }
    float Ascent() const { return ascent_; }

    // how wide UTF-8 `text` is at `scale`
    float Width(std::string_view text, float scale) const;

    // draws `text` with its left at x and its baseline at y, in `color` over
    // what's there (at `alpha`); clipped to the picture
    void Draw(std::vector<Rgb>& image, int width, int height, std::string_view text, float x,
              float y, float scale, const Rgb& color, float alpha) const;

private:
    struct Glyph {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // in the atlas
        float xoff = 0, yoff = 0, advance = 0;
    };
    const Glyph* Find(uint32_t codepoint) const;

    static constexpr int kFirst = 32, kCount = 224;  // ' ' to 0xFF
    std::vector<uint8_t> atlas_;
    int atlas_w_ = 0, atlas_h_ = 0;
    Glyph glyphs_[kCount];
    float height_ = 0, ascent_ = 0;
};

// the next codepoint of UTF-8 text from `at`, moving past it; 0xFFFD for a
// broken sequence
uint32_t NextCodepoint(std::string_view text, size_t& at);

}
