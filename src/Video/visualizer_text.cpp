#include "src/Video/visualizer_text.h"

#include <algorithm>
#include <cmath>

// stb_truetype's own copy for this file alone (ImGui keeps another, static too)
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "src/ThirdParty/stb/stb_truetype.h"

namespace band3::visualizer {

uint32_t NextCodepoint(std::string_view text, size_t& at) {
    const auto byte = [&](size_t i) { return uint8_t(text[i]); };
    const uint8_t c = byte(at);
    size_t length = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (length == 0 || at + length > text.size()) {
        at++;
        return 0xFFFD;
    }
    uint32_t cp = length == 1 ? c : length == 2 ? (c & 0x1F) : length == 3 ? (c & 0x0F) : (c & 0x07);
    for (size_t k = 1; k < length; k++) {
        if ((byte(at + k) >> 6) != 2) {
            at++;
            return 0xFFFD;
        }
        cp = cp << 6 | (byte(at + k) & 0x3F);
    }
    at += length;
    return cp;
}

bool TextFont::Load(std::span<const uint8_t> ttf, float pixel_height) {
    atlas_.clear();
    if (ttf.empty() || pixel_height < 4) return false;
    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) return false;
    const int size = pixel_height > 48 ? 1024 : 512;
    std::vector<uint8_t> atlas(size_t(size) * size_t(size));
    stbtt_bakedchar baked[kCount];
    const int rows = stbtt_BakeFontBitmap(ttf.data(), 0, pixel_height, atlas.data(), size, size,
                                          kFirst, kCount, baked);
    // a negative count is how many fit: the rest show as spaces
    const int fitted = rows > 0 ? kCount : -rows;
    if (fitted == 0) return false;
    for (int i = 0; i < kCount; i++) {
        const stbtt_bakedchar& b = baked[i];
        Glyph& g = glyphs_[i];
        if (i >= fitted) {
            g = Glyph{.advance = pixel_height * 0.3f};
            continue;
        }
        g = Glyph{float(b.x0), float(b.y0), float(b.x1), float(b.y1), b.xoff, b.yoff, b.xadvance};
    }
    const float scale = stbtt_ScaleForPixelHeight(&info, pixel_height);
    int ascent = 0, descent = 0, gap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
    ascent_ = float(ascent) * scale;
    height_ = float(ascent - descent + gap) * scale;
    atlas_ = std::move(atlas);
    atlas_w_ = atlas_h_ = size;
    return true;
}

const TextFont::Glyph* TextFont::Find(uint32_t codepoint) const {
    if (codepoint < uint32_t(kFirst) || codepoint >= uint32_t(kFirst + kCount))
        codepoint = ' ';
    return &glyphs_[codepoint - kFirst];
}

float TextFont::Width(std::string_view text, float scale) const {
    if (!Loaded()) return 0;
    float w = 0;
    for (size_t at = 0; at < text.size();) w += Find(NextCodepoint(text, at))->advance;
    return w * scale;
}

void TextFont::Draw(std::vector<Rgb>& image, int width, int height, std::string_view text,
                    float x, float y, float scale, const Rgb& color, float alpha) const {
    if (!Loaded() || scale <= 0 || alpha <= 0) return;
    const auto texel = [this](float u, float v) {
        // bilinear, outside the atlas clear
        u -= 0.5f;
        v -= 0.5f;
        const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
        const float fu = u - float(x0), fv = v - float(y0);
        const auto at = [this](int tx, int ty) -> float {
            if (tx < 0 || ty < 0 || tx >= atlas_w_ || ty >= atlas_h_) return 0;
            return atlas_[size_t(ty) * size_t(atlas_w_) + size_t(tx)] / 255.0f;
        };
        return (at(x0, y0) * (1 - fu) + at(x0 + 1, y0) * fu) * (1 - fv) +
               (at(x0, y0 + 1) * (1 - fu) + at(x0 + 1, y0 + 1) * fu) * fv;
    };
    float pen = x;
    for (size_t at = 0; at < text.size();) {
        const Glyph& g = *Find(NextCodepoint(text, at));
        const float gw = g.x1 - g.x0, gh = g.y1 - g.y0;
        if (gw > 0 && gh > 0) {
            const float dx0 = pen + g.xoff * scale, dy0 = y + g.yoff * scale;
            const int px0 = std::max(0, int(std::floor(dx0)));
            const int py0 = std::max(0, int(std::floor(dy0)));
            const int px1 = std::min(width, int(std::ceil(dx0 + gw * scale)));
            const int py1 = std::min(height, int(std::ceil(dy0 + gh * scale)));
            for (int py = py0; py < py1; py++) {
                const float v = g.y0 + (float(py) + 0.5f - dy0) / scale;
                for (int px = px0; px < px1; px++) {
                    const float u = g.x0 + (float(px) + 0.5f - dx0) / scale;
                    if (u < g.x0 || u > g.x1 || v < g.y0 || v > g.y1) continue;
                    const float a = texel(u, v) * alpha;
                    if (a <= 0) continue;
                    Rgb& d = image[size_t(py) * size_t(width) + size_t(px)];
                    d = Mix(d, color, std::min(1.0f, a));
                }
            }
        }
        pen += g.advance * scale;
    }
}

}
