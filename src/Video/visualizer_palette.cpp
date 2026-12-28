#include "src/Video/visualizer_palette.h"

#include <algorithm>
#include <cmath>

namespace band3::visualizer {

namespace {

constexpr int kHueBins = 24;
// the least a palette colour's saturation and value are lifted to
constexpr float kMinSaturation = 0.55f;
constexpr float kMinValue = 0.85f;

uint32_t Hash(std::string_view text) {
    uint32_t h = 2166136261u;  // FNV-1a
    for (const char c : text) {
        h ^= uint8_t(c);
        h *= 16777619u;
    }
    return h;
}

float HueDistance(float a, float b) {
    const float d = std::fabs(a - b);
    return std::min(d, 1.0f - d);
}

Rgb Lifted(const Rgb& c) {
    float h, s, v;
    ToHsv(c, h, s, v);
    return FromHsv(h, std::max(s, kMinSaturation), std::max(v, kMinValue));
}

}

Rgb Mix(const Rgb& a, const Rgb& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

Rgb Scale(const Rgb& c, float k) { return {c.r * k, c.g * k, c.b * k}; }

Rgb FromHsv(float h, float s, float v) {
    h = h - std::floor(h);
    const float f = h * 6.0f;
    const int i = int(f) % 6;
    const float p = v * (1 - s), q = v * (1 - s * (f - float(int(f)))),
                t = v * (1 - s * (1 - (f - float(int(f)))));
    switch (i) {
        case 0: return {v, t, p};
        case 1: return {q, v, p};
        case 2: return {p, v, t};
        case 3: return {p, q, v};
        case 4: return {t, p, v};
        default: return {v, p, q};
    }
}

void ToHsv(const Rgb& c, float& h, float& s, float& v) {
    const float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b});
    v = mx;
    const float d = mx - mn;
    s = mx > 0 ? d / mx : 0;
    if (d <= 0) {
        h = 0;
        return;
    }
    if (mx == c.r) {
        h = (c.g - c.b) / d;
    } else if (mx == c.g) {
        h = 2 + (c.b - c.r) / d;
    } else {
        h = 4 + (c.r - c.g) / d;
    }
    h /= 6;
    if (h < 0) h += 1;
}

Palette PaletteFor(std::string_view shortname) {
    const float base = float(Hash(shortname) % 360) / 360.0f;
    Palette p;
    // a main hue, its neighbours and its opposite: colours that sit together
    const float offsets[4] = {0.0f, 0.08f, 0.5f, -0.1f};
    for (int i = 0; i < 4; i++) p.colors[size_t(i)] = FromHsv(base + offsets[i], 0.75f, 1.0f);
    p.dark = FromHsv(base + 0.6f, 0.6f, 0.10f);
    return p;
}

Palette PaletteFromImage(const uint8_t* rgba, int width, int height, std::string_view shortname) {
    if (!rgba || width <= 0 || height <= 0) return PaletteFor(shortname);
    struct Bin {
        double weight = 0;
        double r = 0, g = 0, b = 0;
    };
    std::array<Bin, kHueBins> bins{};
    double dark_r = 0, dark_g = 0, dark_b = 0, dark_n = 0;
    // every pixel of a small picture, every few of a big one
    const int step = std::max(1, std::min(width, height) / 96);
    for (int y = 0; y < height; y += step) {
        for (int x = 0; x < width; x += step) {
            const uint8_t* px = rgba + (size_t(y) * size_t(width) + size_t(x)) * 4;
            const Rgb c{px[0] / 255.0f, px[1] / 255.0f, px[2] / 255.0f};
            float h, s, v;
            ToHsv(c, h, s, v);
            if (v < 0.25f) {
                dark_r += c.r;
                dark_g += c.g;
                dark_b += c.b;
                dark_n += 1;
            }
            if (s < 0.2f || v < 0.2f) continue;
            const double w = double(s) * double(v);
            Bin& bin = bins[size_t(std::min(kHueBins - 1, int(h * kHueBins)))];
            bin.weight += w;
            bin.r += c.r * w;
            bin.g += c.g * w;
            bin.b += c.b * w;
        }
    }
    std::array<int, kHueBins> order{};
    for (int i = 0; i < kHueBins; i++) order[size_t(i)] = i;
    std::sort(order.begin(), order.end(),
              [&bins](int a, int b) { return bins[size_t(a)].weight > bins[size_t(b)].weight; });
    double total = 0;
    for (const Bin& bin : bins) total += bin.weight;
    Palette p = PaletteFor(shortname);
    // black and white art: the shortname's hues
    const double samples = double((width + step - 1) / step) * double((height + step - 1) / step);
    if (total < samples * 0.01) return p;

    std::vector<Rgb> picked;
    std::vector<float> hues;
    for (const int i : order) {
        const Bin& bin = bins[size_t(i)];
        if (bin.weight < total * 0.02 || picked.size() == 4) break;
        const Rgb c{float(bin.r / bin.weight), float(bin.g / bin.weight), float(bin.b / bin.weight)};
        float h, s, v;
        ToHsv(c, h, s, v);
        if (std::any_of(hues.begin(), hues.end(), [h](float o) { return HueDistance(h, o) < 30.0f / 360; }))
            continue;
        picked.push_back(Lifted(c));
        hues.push_back(h);
    }
    if (picked.empty()) return p;
    // fewer than four: the strongest's neighbours and opposite
    const float offsets[3] = {0.08f, 0.5f, -0.1f};
    for (size_t k = 0; picked.size() < 4; k++) {
        picked.push_back(FromHsv(hues.front() + offsets[k % 3] + 0.03f * float(k / 3), 0.7f, 1.0f));
    }
    for (size_t i = 0; i < 4; i++) p.colors[i] = picked[i];
    // the ground: the art's own darks, or the strongest hue dimmed
    if (dark_n > samples * 0.05) {
        p.dark = {float(dark_r / dark_n), float(dark_g / dark_n), float(dark_b / dark_n)};
        float h, s, v;
        ToHsv(p.dark, h, s, v);
        p.dark = FromHsv(s < 0.15f ? hues.front() : h, std::max(s, 0.5f), std::clamp(v, 0.06f, 0.14f));
    } else {
        p.dark = FromHsv(hues.front(), 0.6f, 0.10f);
    }
    return p;
}

Picture ShrinkPicture(const uint8_t* rgba, int width, int height, int size) {
    Picture out;
    if (!rgba || width <= 0 || height <= 0 || size <= 0) return out;
    out.size = size;
    out.pixels.resize(size_t(size) * size_t(size));
    // each pixel the average of the source's under it
    for (int y = 0; y < size; y++) {
        const int y0 = y * height / size, y1 = std::max(y0 + 1, (y + 1) * height / size);
        for (int x = 0; x < size; x++) {
            const int x0 = x * width / size, x1 = std::max(x0 + 1, (x + 1) * width / size);
            double r = 0, g = 0, b = 0;
            int n = 0;
            for (int sy = y0; sy < y1; sy++) {
                for (int sx = x0; sx < x1; sx++) {
                    const uint8_t* px = rgba + (size_t(sy) * size_t(width) + size_t(sx)) * 4;
                    r += px[0];
                    g += px[1];
                    b += px[2];
                    n++;
                }
            }
            out.pixels[size_t(y) * size_t(size) + size_t(x)] = {float(r / n / 255), float(g / n / 255),
                                                               float(b / n / 255)};
        }
    }
    return out;
}

void LevelPicture(Picture& picture) {
    if (picture.pixels.empty()) return;
    const auto luma = [](const Rgb& c) { return 0.3f * c.r + 0.59f * c.g + 0.11f * c.b; };

    // the range: its darkest and brightest 2% left out, so a speck of white
    // or a black border doesn't hold the rest back
    std::vector<float> lumas;
    lumas.reserve(picture.pixels.size());
    for (const Rgb& c : picture.pixels) lumas.push_back(luma(c));
    std::sort(lumas.begin(), lumas.end());
    const size_t n = lumas.size();
    // the black point moves down only from near black: a pale cover with no
    // blacks of its own is scaled up toward white, never darkened
    constexpr float kMaxBlackPoint = 0.08f;
    const float lo = std::min(lumas[n * 2 / 100], kMaxBlackPoint);
    const float hi = lumas[std::min(n - 1, n * 98 / 100)];
    // under this the picture is one colour: nothing to stretch
    constexpr float kMinRange = 0.05f;
    if (hi - lo >= kMinRange) {
        const float scale = 1.0f / (hi - lo);
        for (Rgb& c : picture.pixels) {
            c.r = std::clamp((c.r - lo) * scale, 0.0f, 1.0f);
            c.g = std::clamp((c.g - lo) * scale, 0.0f, 1.0f);
            c.b = std::clamp((c.b - lo) * scale, 0.0f, 1.0f);
        }
    }

    // a dark picture's mid-tones lifted until its average reaches this
    constexpr float kTargetMean = 0.42f;
    // no lift past this gamma, so a nearly black cover doesn't wash out grey
    constexpr float kMinGamma = 0.35f;
    double sum = 0;
    for (const Rgb& c : picture.pixels) sum += luma(c);
    const float mean = float(sum / double(n));
    if (mean <= 0.0f || mean >= kTargetMean) return;
    const float gamma = std::max(kMinGamma, std::log(kTargetMean) / std::log(mean));
    for (Rgb& c : picture.pixels) {
        c.r = std::pow(c.r, gamma);
        c.g = std::pow(c.g, gamma);
        c.b = std::pow(c.b, gamma);
    }
}

}
