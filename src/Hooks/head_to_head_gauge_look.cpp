#include "src/Hooks/head_to_head_gauge_look.h"
#include <algorithm>
#include <cmath>

// Head to Head's gauge, how it looks (head_to_head_gauge_look.h).

namespace band3::head_to_head::gauge {

namespace {

float Channel(uint32_t colour, int shift) { return float((colour >> shift) & 0xFF); }

uint32_t Pack(float r, float g, float b, float a) {
    auto c = [](float v) { return uint32_t(std::clamp(std::lround(v), 0L, 255L)); };
    return c(a) << 24 | c(b) << 16 | c(g) << 8 | c(r);
}

// a blur of `sigma` pixels over one row or column of alphas, as three box
// blurs (close to a Gaussian), in place; `stride` between neighbours
void BoxBlur3(std::vector<float>& a, size_t first, int count, size_t stride, float sigma) {
    if (sigma < 0.3f || count <= 1) return;
    // three boxes of width w: w * w = 12 sigma^2 / 3 + 1
    const int radius = std::max(1, int(std::lround((std::sqrt(4.0f * sigma * sigma + 1.0f) - 1.0f) / 2.0f)));
    std::vector<float> line(static_cast<size_t>(count)), out(static_cast<size_t>(count));
    for (int i = 0; i < count; i++) line[size_t(i)] = a[first + size_t(i) * stride];
    for (int pass = 0; pass < 3; pass++) {
        float sum = 0;
        const int w = radius * 2 + 1;
        for (int i = -radius; i <= radius; i++) sum += (i >= 0 && i < count) ? line[size_t(i)] : 0.0f;
        for (int i = 0; i < count; i++) {
            out[size_t(i)] = sum / float(w);
            const int add = i + radius + 1, drop = i - radius;
            if (add < count) sum += line[size_t(add)];
            if (drop >= 0) sum -= line[size_t(drop)];
        }
        line.swap(out);
    }
    for (int i = 0; i < count; i++) a[first + size_t(i) * stride] = line[size_t(i)];
}

}  // namespace

uint32_t Faded(uint32_t colour, float alpha) {
    return Pack(Channel(colour, 0), Channel(colour, 8), Channel(colour, 16),
                Channel(colour, 24) * std::clamp(alpha, 0.0f, 1.0f));
}

uint32_t Mix(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto at = [&](int shift) { return Channel(a, shift) + (Channel(b, shift) - Channel(a, shift)) * t; };
    return Pack(at(0), at(8), at(16), at(24));
}

uint32_t GradientAt(std::span<const Stop> stops, float t) {
    if (stops.empty()) return kClear;
    if (t <= stops.front().at) return stops.front().colour;
    for (size_t i = 1; i < stops.size(); i++) {
        if (t <= stops[i].at) {
            const float span = stops[i].at - stops[i - 1].at;
            return Mix(stops[i - 1].colour, stops[i].colour, span > 0 ? (t - stops[i - 1].at) / span : 1.0f);
        }
    }
    return stops.back().colour;
}

// Lettering --------------------------------------------------------------------------

song_pick_qr::Line SetLine(const milo::Font& font, std::string_view text, float px, float tracking,
                           int texture_w, int texture_h) {
    song_pick_qr::Line line = song_pick_qr::Layout(font, text, px, texture_w, texture_h);
    if (tracking == 0 || line.glyphs.empty()) return line;
    // CSS's letter-spacing: after every letter, the last included
    const float step = tracking * px;
    for (size_t i = 0; i < line.glyphs.size(); i++) line.glyphs[i].x += float(i) * step;
    line.width += float(text.size()) * step;
    return line;
}

TextImage RasterizeRgba(const song_pick_qr::Line& line, const http::Image& texture, int height) {
    TextImage image;
    if (height <= 0 || line.width <= 0 || texture.width <= 0 || texture.height <= 0) return image;
    image.width = int(std::ceil(line.width));
    image.height = height;
    image.rgba.assign(size_t(image.width) * size_t(height) * 4, 0);
    auto texel = [&](float sx, float sy) -> const uint8_t* {
        const int tx = std::clamp(int(sx), 0, texture.width - 1);
        const int ty = std::clamp(int(sy), 0, texture.height - 1);
        return &texture.rgba[(size_t(ty) * size_t(texture.width) + size_t(tx)) * 4];
    };
    for (const song_pick_qr::Placed& g : line.glyphs) {
        if (g.w <= 0) continue;
        // texture pixels per image pixel each way, and samples enough to see
        // every texel a pixel covers
        const float step_x = g.src_w / g.w, step_y = g.src_h / float(height);
        const int n = std::clamp(int(std::ceil(std::max(step_x, step_y))) + 1, 1, 16);
        const int x0 = std::max(0, int(std::floor(g.x)));
        const int x1 = std::min(image.width, int(std::ceil(g.x + g.w)));
        for (int y = 0; y < height; y++) {
            for (int x = x0; x < x1; x++) {
                // premultiplied sums: a pixel half outline, half clear is a
                // half-clear black, not a grey
                float r = 0, gr = 0, b = 0, a = 0;
                for (int j = 0; j < n; j++) {
                    const float py = float(y) + (float(j) + 0.5f) / float(n);
                    for (int i = 0; i < n; i++) {
                        const float px = float(x) + (float(i) + 0.5f) / float(n);
                        // samples off the glyph count as clear
                        if (px < g.x || px >= g.x + g.w) continue;
                        const uint8_t* t = texel(g.src_x + (px - g.x) * step_x, g.src_y + py * step_y);
                        const float ta = float(t[3]);
                        r += float(t[0]) * ta;
                        gr += float(t[1]) * ta;
                        b += float(t[2]) * ta;
                        a += ta;
                    }
                }
                uint8_t* out = &image.rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
                const float alpha = a / float(n * n);
                // where kerning overlaps two glyphs, the stronger
                if (alpha <= float(out[3]) || a <= 0) continue;
                out[0] = uint8_t(std::lround(r / a));
                out[1] = uint8_t(std::lround(gr / a));
                out[2] = uint8_t(std::lround(b / a));
                out[3] = uint8_t(std::lround(alpha));
            }
        }
    }
    return image;
}

void TintRows(TextImage& image, std::span<const Stop> stops) {
    const int top = image.pad, rows = image.height - 2 * image.pad;
    if (rows <= 0) return;
    for (int y = 0; y < image.height; y++) {
        const uint32_t tint = GradientAt(stops, (float(y - top) + 0.5f) / float(rows));
        for (int x = 0; x < image.width; x++) {
            uint8_t* p = &image.rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
            for (int c = 0; c < 3; c++) p[c] = uint8_t(std::lround(float(p[c]) * Channel(tint, c * 8) / 255.0f));
        }
    }
}

TextImage WithShadows(const TextImage& image, std::span<const Shadow> shadows) {
    if (image.width <= 0 || image.height <= 0) return image;
    float reach = 0;
    for (const Shadow& s : shadows) reach = std::max(reach, std::fabs(s.dy) + 1.5f * s.blur);
    const int pad = int(std::ceil(reach));
    TextImage out;
    out.pad = image.pad + pad;
    out.width = image.width + 2 * pad;
    out.height = image.height + 2 * pad;
    const size_t w = size_t(out.width), h = size_t(out.height);
    // the shadows' alpha together, 0..1
    std::vector<float> shade(w * h, 0.0f);
    for (const Shadow& s : shadows) {
        std::vector<float> a(w * h, 0.0f);
        const int dy = int(std::lround(s.dy));
        for (int y = 0; y < image.height; y++) {
            const int ty = y + pad + dy;
            if (ty < 0 || ty >= out.height) continue;
            for (int x = 0; x < image.width; x++) {
                a[size_t(ty) * w + size_t(x + pad)] =
                    float(image.rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4 + 3]) / 255.0f;
            }
        }
        const float sigma = s.blur / 2;
        for (size_t y = 0; y < h; y++) BoxBlur3(a, y * w, int(w), 1, sigma);
        for (size_t x = 0; x < w; x++) BoxBlur3(a, x, int(h), w, sigma);
        for (size_t i = 0; i < a.size(); i++) {
            shade[i] = 1.0f - (1.0f - shade[i]) * (1.0f - std::clamp(a[i] * s.alpha, 0.0f, 1.0f));
        }
    }
    out.rgba.assign(w * h * 4, 0);
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t* o = &out.rgba[(y * w + x) * 4];
            const float sa = shade[y * w + x];
            float r = 0, g = 0, b = 0, ta = 0;
            const int ix = int(x) - pad, iy = int(y) - pad;
            if (ix >= 0 && iy >= 0 && ix < image.width && iy < image.height) {
                const uint8_t* t = &image.rgba[(size_t(iy) * size_t(image.width) + size_t(ix)) * 4];
                r = t[0];
                g = t[1];
                b = t[2];
                ta = float(t[3]) / 255.0f;
            }
            // the letters over black
            const float a = ta + sa * (1 - ta);
            if (a <= 0) continue;
            o[0] = uint8_t(std::lround(r * ta / a));
            o[1] = uint8_t(std::lround(g * ta / a));
            o[2] = uint8_t(std::lround(b * ta / a));
            o[3] = uint8_t(std::lround(a * 255.0f));
        }
    }
    return out;
}

// Fitting ----------------------------------------------------------------------------

namespace {

// a name cut by `cut` characters, ".." after what's left
std::string Cut(const std::string& name, size_t cut) {
    if (cut == 0) return name;
    if (cut >= name.size()) return "..";
    std::string out = name.substr(0, name.size() - cut);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "..";
}

}  // namespace

Ends FitEnds(const Layout& layout, const std::array<std::string, 2>& names, int playing, const Measure& measure) {
    // an end's lettering with its name at `scale` (the gem and its gap stay
    // their size: NameRoom's)
    auto end_w = [&](int side, const std::string& name, float scale) {
        float w = measure(name, layout.name_px * scale, 0);
        if (side == playing) w += layout.gap * scale + measure(kPlaying, layout.playing_px * scale, kPlayingTracking);
        return w;
    };
    Ends ends;
    ends.names = names;
    ends.scale = NameScale(layout, end_w(kLeft, names[kLeft], 1), end_w(kRight, names[kRight], 1));
    const float room = NameRoom(layout);
    std::array<size_t, 2> cut{0, 0};
    auto total = [&] {
        return end_w(kLeft, ends.names[kLeft], ends.scale) + end_w(kRight, ends.names[kRight], ends.scale);
    };
    while (total() > room + 0.01f) {
        // the wider name loses a character
        const float lw = measure(ends.names[kLeft], layout.name_px * ends.scale, 0);
        const float rw = measure(ends.names[kRight], layout.name_px * ends.scale, 0);
        const int side = lw >= rw ? kLeft : kRight;
        if (cut[size_t(side)] >= names[size_t(side)].size()) break;
        cut[size_t(side)]++;
        ends.names[size_t(side)] = Cut(names[size_t(side)], cut[size_t(side)]);
    }
    return ends;
}

Fitted FitSub(std::string_view sub, float px, float room, const Measure& measure) {
    Fitted f{std::string(sub), 1.0f};
    const float full = measure(sub, px, kSubTracking);
    if (full <= room || full <= 0) return f;
    f.scale = std::max(kMinNameScale, room / full);
    if (measure(f.text, px * f.scale, kSubTracking) <= room) return f;
    // the name before " +x.x%", else the end, loses characters
    const size_t plus = sub.find(" +");
    const std::string name(sub.substr(0, plus == std::string_view::npos ? sub.size() : plus));
    const std::string tail(plus == std::string_view::npos ? std::string_view() : sub.substr(plus));
    for (size_t cut = 1; cut <= name.size(); cut++) {
        f.text = Cut(name, cut) + tail;
        if (measure(f.text, px * f.scale, kSubTracking) <= room) break;
    }
    return f;
}

}  // namespace band3::head_to_head::gauge
