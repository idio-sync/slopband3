#include "src/Video/visualizer_styles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace band3::visualizer {

namespace {

// how long a fade between looks (or sections, for the slow ones) takes
constexpr float kFadeSeconds = 0.8f;
// the flash limit: the picture's mean brightness rises at most this much a
// second, so a swing of a tenth (a flash, as WCAG counts them) takes a third
// of a second: no more than three a second
constexpr float kMaxLumaRise = 0.3f;

float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float Fract(float v) { return v - std::floor(v); }
float Smooth(float e0, float e1, float v) {
    const float t = Clamp01((v - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}

uint32_t Hash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}
uint32_t Hash(std::string_view text) {
    uint32_t h = 2166136261u;
    for (const char c : text) {
        h ^= uint8_t(c);
        h *= 16777619u;
    }
    return h;
}
float Rand(uint32_t a, uint32_t b = 0, uint32_t c = 0) {
    return float(Hash(a * 73856093u ^ Hash(b * 19349663u ^ Hash(c * 83492791u)))) / 4294967296.0f;
}

// smooth noise in two directions, 0..1
float Noise(float x, float y) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    const float fx = x - float(xi), fy = y - float(yi);
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const auto r = [](int a, int b) { return Rand(uint32_t(a), uint32_t(b), 7); };
    const float a = r(xi, yi), b = r(xi + 1, yi), c = r(xi, yi + 1), d = r(xi + 1, yi + 1);
    return (a * (1 - sx) + b * sx) * (1 - sy) + (c * (1 - sx) + d * sx) * sy;
}

float Motion(Intensity i) {
    return i == Intensity::kCalm ? 0.55f : i == Intensity::kWild ? 1.45f : 1.0f;
}
float Brightness(Intensity i) {
    return i == Intensity::kCalm ? 0.75f : i == Intensity::kWild ? 1.15f : 1.0f;
}

// each part's colour from the palette
Rgb PartColor(const Palette& p, int part) {
    switch (part) {
        case kGuitar: return p.colors[0];
        case kBass: return p.colors[2];
        case kDrums: return p.colors[1];
        case kVocals: return Mix(p.colors[0], Rgb{1, 1, 1}, 0.55f);
        case kKeys: return p.colors[3];
        default: return Mix(p.dark, p.colors[3], 0.5f);
    }
}

void Add(Rgb& d, const Rgb& c, float k) {
    d.r += c.r * k;
    d.g += c.g * k;
    d.b += c.b * k;
}

// a soft light's falloff at squared distance d2 for radius r: 1 at its middle
float Glow(float d2, float r) {
    const float q = 1.0f + d2 / (r * r);
    return 1.0f / (q * q);
}

// bilinear from a picture, clamped at its edges
template <typename Get>
Rgb Bilinear(Get get, int w, int h, float x, float y) {
    x = std::clamp(x - 0.5f, 0.0f, float(w - 1));
    y = std::clamp(y - 0.5f, 0.0f, float(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const Rgb a = get(x0, y0), b = get(x1, y0), c = get(x0, y1), d = get(x1, y1);
    return Mix(Mix(a, b, fx), Mix(c, d, fx), fy);
}

// the colour the venue's lights show, or none
std::optional<Rgb> LightsColor(const StageLights& l) {
    const float total = l.red + l.yellow + l.green + l.blue;
    if (total <= 0) return std::nullopt;
    Rgb c{};
    Add(c, Rgb{1.0f, 0.12f, 0.1f}, l.red / total);
    Add(c, Rgb{1.0f, 0.8f, 0.1f}, l.yellow / total);
    Add(c, Rgb{0.15f, 1.0f, 0.25f}, l.green / total);
    Add(c, Rgb{0.15f, 0.35f, 1.0f}, l.blue / total);
    return c;
}

bool GenreHas(std::string_view genre, std::initializer_list<std::string_view> words) {
    std::string lower(genre);
    for (char& c : lower) c = char(std::tolower(uint8_t(c)));
    for (const std::string_view w : words) {
        if (lower.find(w) != std::string::npos) return true;
    }
    return false;
}

}

std::optional<Style> ParseStyle(std::string_view name) {
    for (int i = 0; i < int(Style::kCount); i++) {
        if (StyleName(Style(i)) == name) return Style(i);
    }
    return std::nullopt;
}

std::string_view StyleName(Style style) {
    switch (style) {
        case Style::kAlbumArt: return "album_art";
        case Style::kBand: return "band";
        case Style::kWarp: return "warp";
        case Style::kLyrics: return "lyrics";
        case Style::kLedWall: return "led_wall";
        case Style::kSpectrum: return "spectrum";
        case Style::kMilkdrop: return "milkdrop";
        default: return "";
    }
}

Style StepStyle(Style style, int step) {
    const int n = int(Style::kCount);
    return Style(((int(style) + step) % n + n) % n);
}

Intensity ParseIntensity(std::string_view name) {
    if (name == "calm") return Intensity::kCalm;
    if (name == "wild") return Intensity::kWild;
    return Intensity::kNormal;
}

Style AutoStyle(std::string_view shortname, std::string_view genre, bool band_shown,
                bool has_lyrics, bool milkdrop) {
    // the looks that suit the genre, most suited first
    std::vector<Style> looks;
    if (GenreHas(genre, {"metal", "punk", "grunge", "hard", "emo", "prog"})) {
        looks = {Style::kLedWall, Style::kSpectrum, Style::kWarp, Style::kBand};
    } else if (GenreHas(genre, {"pop", "dance", "electronic", "hip", "rap", "urban", "r&b",
                                "soul", "funk", "new wave", "reggae", "ska", "latin"})) {
        looks = {Style::kWarp, Style::kSpectrum, Style::kLedWall, Style::kAlbumArt};
    } else if (GenreHas(genre, {"indie", "alternative", "folk", "country", "blues", "jazz",
                                "classical", "singer", "inspirational", "novelty"})) {
        looks = {Style::kAlbumArt, Style::kLyrics, Style::kBand, Style::kWarp};
    } else {
        looks = {Style::kAlbumArt, Style::kBand, Style::kLedWall, Style::kSpectrum, Style::kWarp,
                 Style::kLyrics};
    }
    // MilkDrop's presets, where there are any: first for the songs the warp
    // suits best, among the rest for others
    if (milkdrop) {
        if (looks.front() == Style::kWarp) {
            looks.insert(looks.begin(), Style::kMilkdrop);
        } else {
            looks.push_back(Style::kMilkdrop);
        }
    }
    // in front of the band, the busy ones are mush, and the lyrics' place is
    // taken by the singer's own
    std::erase_if(looks, [&](Style s) {
        if (s == Style::kLyrics) return band_shown || !has_lyrics;
        if (s == Style::kWarp || s == Style::kMilkdrop) return band_shown;
        return false;
    });
    if (looks.empty()) looks = {band_shown ? Style::kLedWall : Style::kAlbumArt};
    return looks[Hash(shortname) % looks.size()];
}

void Renderer::Render(Style style, const FrameInputs& in, int w, int h, video::RgbFrame& out) {
    w = std::max(16, w);
    h = std::max(9, h);
    float dt = float(in.t - last_t_);
    const bool jumped = !(dt >= 0 && dt < 1.0f) || w != w_ || h != h_;
    if (jumped) {
        // a seek, a restart, or the first frame: no trails or fades from before
        dt = 1.0f / 30;
        trail_.clear();
        peaks_.clear();
        bars_.clear();
        fade_left_ = 0;
        shown_luma_ = 0;
    }
    w_ = w;
    h_ = h;
    last_t_ = in.t;
    image_.resize(size_t(w) * size_t(h));
    // a new look, or a new section for the slow ones: fade from the last frame
    const bool slow = style == Style::kAlbumArt || style == Style::kWarp;
    const bool new_look = last_style_ && *last_style_ != style;
    const bool new_section = slow && in.since_section < dt && in.section >= 0;
    if (!jumped && (new_look || new_section)) {
        fade_ = image_;
        fade_left_ = kFadeSeconds;
    }
    last_style_ = style;

    switch (style) {
        case Style::kAlbumArt: DrawAlbumArt(in); break;
        case Style::kBand: DrawBand(in); break;
        case Style::kWarp: DrawWarp(in, dt); break;
        case Style::kLyrics: DrawLyrics(in); break;
        case Style::kLedWall: DrawLedWall(in); break;
        case Style::kMilkdrop:
            if (in.external && in.external->size() == image_.size()) {
                image_ = *in.external;
            } else {
                DrawWarp(in, dt);
            }
            break;
        default: DrawSpectrum(in, dt); break;
    }
    Finish(in, dt);

    out.width = uint32_t(w);
    out.height = uint32_t(h);
    out.pixel_aspect = float(9 * w) / float(16 * h);
    out.time = in.t;
    out.pixels.resize(image_.size());
    for (size_t i = 0; i < image_.size(); i++) {
        const Rgb& c = image_[i];
        const auto byte = [](float v) { return uint32_t(std::lround(Clamp01(v) * 255.0f)); };
        out.pixels[i] = 0xFF000000u | byte(c.r) << 16 | byte(c.g) << 8 | byte(c.b);
    }
}

// The album art, big and blurred, drifting and turning slowly; brighter on
// the kick, a ring out from the middle on each beat, and the guitar and bass
// glowing at the sides. Without art, the palette's colours drift instead.
void Renderer::DrawAlbumArt(const FrameInputs& in) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    const float t = float(in.t);
    const float seed = float(std::max(0, in.section)) * 3.7f;
    // most of the cover across the screen's width, so it reads as the cover
    const float zoom = 0.85f - 0.05f * in.kick * m;
    const float cx = 0.5f + 0.14f * std::sin(t * 0.045f * m + seed);
    const float cy = 0.5f + 0.14f * std::cos(t * 0.037f * m + seed * 1.3f);
    const float angle = 0.08f * std::sin(t * 0.03f * m + seed);
    const float ca = std::cos(angle), sa = std::sin(angle);
    // the cover's levelled (LevelPicture); Finish dims it under the band and
    // the highways as it does every look
    const float lift = 0.6f + 0.2f * in.kick * m + 0.1f * in.audio.band[kLow];
    const float aspect = float(w_) / float(h_);
    const Picture* art = in.art;
    for (int y = 0; y < h_; y++) {
        const float sy = (float(y) + 0.5f) / float(h_) - 0.5f;
        for (int x = 0; x < w_; x++) {
            const float sx = ((float(x) + 0.5f) / float(w_) - 0.5f) * aspect;
            // the screen's point in the picture: it covers the screen's width
            const float u = cx + (sx * ca - sy * sa) * zoom / aspect;
            const float v = cy + (sx * sa + sy * ca) * zoom / aspect;
            Rgb c;
            if (art && art->size > 0) {
                // mirrored past its edges, so drifting never shows them
                const float mu = std::fabs(Fract(u * 0.5f) * 2 - 1);
                const float mv = std::fabs(Fract(v * 0.5f) * 2 - 1);
                c = Bilinear([art](int ax, int ay) { return art->At(ax, ay); }, art->size, art->size,
                             (1 - mu) * float(art->size), (1 - mv) * float(art->size));
            } else {
                const float n1 = Noise(u * 3 + t * 0.05f, v * 3), n2 = Noise(u * 2 - 9, v * 2 + t * 0.04f);
                c = Mix(Mix(p.dark, p.colors[0], n1), p.colors[2], n2 * 0.6f);
            }
            image_[size_t(y) * size_t(w_) + size_t(x)] = Scale(c, lift);
        }
    }
    // a ring out from the middle each beat
    const float phase = float(in.beat.beat_phase);
    const float ring_r = (0.08f + phase * 0.9f) * float(h_);
    const float ring_w = (0.015f + 0.03f * phase) * float(h_);
    const float ring_k = (1 - phase) * (1 - phase) * 0.35f * m;
    const Rgb ring_c = p.colors[size_t(std::abs(in.beat.beat) % 4)];
    // the sides: guitar's left, bass's right
    const float left_k = 0.35f * std::max(in.audio.level[kGuitar], in.hit[kGuitar] * 0.8f);
    const float right_k = 0.35f * std::max(in.audio.level[kBass], in.hit[kBass] * 0.8f);
    const float side_r = 0.35f * float(h_);
    for (int y = 0; y < h_; y++) {
        const float dy = float(y) - float(h_) * 0.5f;
        for (int x = 0; x < w_; x++) {
            const float dx = float(x) - float(w_) * 0.5f;
            Rgb& d = image_[size_t(y) * size_t(w_) + size_t(x)];
            const float r = std::sqrt(dx * dx + dy * dy);
            const float ring = (r - ring_r) / ring_w;
            if (ring_k > 0.001f && std::fabs(ring) < 3) Add(d, ring_c, ring_k * std::exp(-ring * ring));
            const float lx = float(x) - float(w_) * 0.1f, rx = float(x) - float(w_) * 0.9f;
            if (left_k > 0.001f) Add(d, p.colors[0], left_k * Glow(lx * lx + dy * dy, side_r));
            if (right_k > 0.001f) Add(d, p.colors[1], right_k * Glow(rx * rx + dy * dy, side_r));
        }
    }
}

// A light for each part the song has where its player stands: guitar left,
// keys behind right, drums at the back, vocals at the front, bass right. Each
// swells with its part's loudness and flares, with a beam upward, on its notes.
void Renderer::DrawBand(const FrameInputs& in) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    // the ground: dark, a little lighter low down, where the backing hazes
    const float haze = 0.12f * std::max(in.audio.level[kBacking], in.audio.band[kLow] * 0.6f);
    for (int y = 0; y < h_; y++) {
        const float fy = float(y) / float(h_);
        const Rgb row = Mix(Scale(p.dark, 0.7f), Mix(p.dark, p.colors[3], haze * 2), Smooth(0.4f, 1.0f, fy));
        for (int x = 0; x < w_; x++) image_[size_t(y) * size_t(w_) + size_t(x)] = row;
    }
    struct Spot {
        int part;
        float x, y;
    };
    static constexpr Spot kSpots[] = {
        {kDrums, 0.50f, 0.30f}, {kKeys, 0.70f, 0.38f}, {kGuitar, 0.18f, 0.55f},
        {kBass, 0.84f, 0.55f},  {kVocals, 0.50f, 0.62f},
    };
    for (const Spot& s : kSpots) {
        if (!in.present[size_t(s.part)]) continue;
        const float level = in.audio.level[size_t(s.part)];
        const float hit = in.hit[size_t(s.part)];
        const Rgb c = PartColor(p, s.part);
        const float r = (0.05f + 0.06f * level + 0.05f * hit * m) * float(h_);
        const float core = 0.25f + 0.55f * level + 0.7f * hit * m;
        const float ox = s.x * float(w_), oy = s.y * float(h_);
        // the beam: up from the light, as wide as its flare
        const float beam_w = (0.012f + 0.03f * hit) * float(h_);
        const float beam_k = 0.45f * hit * m;
        const int reach = int(r * 4);
        const int x0 = std::max(0, int(ox) - reach), x1 = std::min(w_, int(ox) + reach);
        const int y0 = std::max(0, int(oy) - reach), y1 = std::min(h_, int(oy) + reach);
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                const float dx = float(x) - ox, dy = float(y) - oy;
                const float d2 = dx * dx + dy * dy;
                Rgb& d = image_[size_t(y) * size_t(w_) + size_t(x)];
                Add(d, c, core * Glow(d2, r) + 0.25f * core * Glow(d2, r * 2.5f));
                // a white middle on a flare
                Add(d, Rgb{1, 1, 1}, 0.4f * hit * Glow(d2, r * 0.35f));
            }
        }
        if (beam_k > 0.01f) {
            const int bx0 = std::max(0, int(ox - beam_w * 3)), bx1 = std::min(w_, int(ox + beam_w * 3) + 1);
            for (int y = 0; y < std::min(h_, int(oy)); y++) {
                const float up = (oy - float(y)) / oy;  // 0 at the light, 1 at the top
                const float k = beam_k * (1 - up) * (1 - up);
                for (int x = bx0; x < bx1; x++) {
                    const float dx = (float(x) - ox) / beam_w;
                    Add(image_[size_t(y) * size_t(w_) + size_t(x)], c, k * std::exp(-dx * dx));
                }
            }
        }
    }
}

// Feedback: last frame drawn again a little smaller and turned, so what's
// drawn trails off in a swirl, the turn pushed by the bass and the zoom by the
// kick; a ring each frame, its size the mids' and its wobble the highs', in
// the beat's colour. The turn changes direction with each section.
void Renderer::DrawWarp(const FrameInputs& in, float dt) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    const float t = float(in.t);
    const float frames = dt * 30.0f;  // the warp's steps are a 30 fps frame's
    const float dir = (std::max(0, in.section) % 2) ? 1.0f : -1.0f;
    const float turn = dir * (0.006f + 0.02f * in.audio.band[kLow] * m) * frames;
    const float zoom = 1.0f - (0.012f + 0.02f * in.kick * m) * frames;
    const float decay = std::pow(0.9f, frames);
    const float ct = std::cos(turn), st = std::sin(turn);
    const float cx = float(w_) * 0.5f, cy = float(h_) * 0.5f;
    const bool have_trail = trail_.size() == image_.size();
    const float ring_r = (0.24f + 0.1f * in.audio.band[kMid] * m) * float(h_);
    const float ring_w = (0.008f + 0.02f * in.kick * m) * float(h_);
    const float wobble = 0.06f + 0.2f * in.audio.band[kHigh] * m;
    const Rgb ring_c = Mix(p.colors[size_t(std::abs(in.beat.beat) % 4)],
                           p.colors[size_t(std::abs(in.beat.beat + 1) % 4)], float(in.beat.beat_phase));
    const float ring_k = 0.5f + 0.7f * in.kick * m + 0.3f * in.snare * m;
    const float outer_r = 0.46f * float(h_);
    const float swirl_k = 9.0f / float(h_), swirl_t = t * 1.3f * m;
    for (int y = 0; y < h_; y++) {
        for (int x = 0; x < w_; x++) {
            const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
            Rgb c{};
            const float r = std::sqrt(dx * dx + dy * dy);
            if (have_trail) {
                // where this pixel was last frame: further out, turned back, and
                // swirled (a small turn: cos and sin to second order)
                const float swirl = 0.03f * std::sin(r * swirl_k - swirl_t) * frames;
                const float cs = 1 - swirl * swirl * 0.5f, sn = swirl;
                const float rx = dx * cs - dy * sn, ry = dx * sn + dy * cs;
                const float sx = (rx * ct - ry * st) * zoom + cx, sy = (rx * st + ry * ct) * zoom + cy;
                c = Scale(Bilinear([this](int ax, int ay) { return trail_[size_t(ay) * size_t(w_) + size_t(ax)]; },
                                   w_, h_, sx, sy),
                          decay);
            }
            // the ring, only near it
            if (std::fabs(r - ring_r) < ring_r * wobble + ring_w * 3) {
                const float theta = std::atan2(dy, dx);
                const float wobbled = ring_r * (1 + wobble * std::sin(theta * 5 + t * 2 * m) *
                                                        std::sin(theta * 3 - t * 1.1f));
                const float ring = (r - wobbled) / ring_w;
                if (std::fabs(ring) < 3) Add(c, ring_c, ring_k * 0.25f * std::exp(-ring * ring));
            }
            // the cymbals: a thin ring at the edge
            const float outer = (r - outer_r) / (0.006f * float(h_));
            if (in.cymbal > 0.02f && std::fabs(outer) < 3)
                Add(c, p.colors[3], 0.35f * in.cymbal * std::exp(-outer * outer));
            image_[size_t(y) * size_t(w_) + size_t(x)] = c;
        }
    }
    // never lighter than a glow: trails that would pile up are held
    for (Rgb& c : image_) {
        const float mx = std::max({c.r, c.g, c.b});
        if (mx > 1.2f) c = Scale(c, 1.2f / mx);
    }
    trail_ = image_;
}

// The lead vocals' line, big and faint, its syllables lit as they're sung,
// the next line under it; between lines, the section's name a moment as it
// starts. A slow wash of the palette behind, a little brighter on the beat.
void Renderer::DrawLyrics(const FrameInputs& in) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    const float t = float(in.t);
    const float pulse = 0.08f * (1 - float(in.beat.beat_phase)) * m;
    for (int y = 0; y < h_; y++) {
        const float fy = float(y) / float(h_);
        for (int x = 0; x < w_; x++) {
            const float fx = float(x) / float(w_);
            const float n = Noise(fx * 2.5f + t * 0.03f * m, fy * 2.5f - t * 0.02f * m);
            image_[size_t(y) * size_t(w_) + size_t(x)] =
                Mix(p.dark, Scale(Mix(p.colors[2], p.colors[3], n), 0.3f + pulse), 0.35f * n);
        }
    }
    const TextFont* font = in.font;
    if (!font || !font->Loaded()) return;
    const double now_ms = in.t * 1000.0;
    const auto words = [](const lyrics::Line& line) {
        // each syllable's text with the space after it, as the line shows it
        std::vector<std::string> out;
        for (size_t i = 0; i < line.syllables.size(); i++) {
            std::string s = line.syllables[i].text;
            if (!line.syllables[i].join && i + 1 < line.syllables.size()) s += ' ';
            out.push_back(std::move(s));
        }
        return out;
    };
    const auto draw_line = [&](const lyrics::Line& line, float baseline, float max_px, float alpha,
                               bool lit) {
        const std::vector<std::string> parts = words(line);
        std::string whole;
        for (const std::string& s : parts) whole += s;
        float scale = max_px / font->Height();
        const float width = font->Width(whole, scale);
        if (width > float(w_) * 0.9f) scale *= float(w_) * 0.9f / width;
        float x = (float(w_) - font->Width(whole, scale)) * 0.5f;
        for (size_t i = 0; i < parts.size(); i++) {
            const lyrics::Syllable& syl = line.syllables[i];
            Rgb c = Scale(Mix(p.colors[2], Rgb{1, 1, 1}, 0.35f), 0.8f);
            float a = alpha * 0.45f;
            if (lit && now_ms >= syl.end_ms) {
                c = p.colors[0];
                a = alpha * 0.85f;
            } else if (lit && now_ms >= syl.start_ms) {
                c = Mix(p.colors[0], Rgb{1, 1, 1}, 0.6f);
                a = alpha;
            }
            font->Draw(image_, w_, h_, parts[i], x, baseline, scale, c, a);
            x += font->Width(parts[i], scale);
        }
    };
    const float big = 0.12f * float(h_);
    const float baseline = 0.30f * float(h_);
    if (in.line) {
        const lyrics::Line& line = *in.line;
        // in over a quarter second before it, out over one after
        const float in_a = Smooth(float(line.start_ms) - 900, float(line.start_ms) - 250, float(now_ms));
        const float out_a = 1 - Smooth(float(line.end_ms), float(line.end_ms) + 250, float(now_ms));
        draw_line(line, baseline, big, std::min(in_a, out_a), true);
        if (in.next_line)
            draw_line(*in.next_line, baseline + big * 1.1f, big * 0.55f, 0.6f * std::min(in_a, out_a),
                      false);
    } else if (in.since_section < 3.0 && !in.section_name.empty()) {
        // no one singing: the section's name, as it starts
        const float a = Smooth(0.0f, 0.4f, float(in.since_section)) *
                        (1 - Smooth(2.2f, 3.0f, float(in.since_section)));
        std::string name(in.section_name);
        for (char& c : name) c = char(std::toupper(uint8_t(c)));
        const float scale = big * 0.6f / font->Height();
        font->Draw(image_, w_, h_, name, (float(w_) - font->Width(name, scale)) * 0.5f, baseline,
                   scale, p.colors[1], 0.5f * a);
    }
}

// An LED wall: a grid of round lights, each pattern held for eight bars and
// changed with the section; in the venue's light colours while they're on,
// else the palette's. Unlit, each still shows faintly, so the wall reads.
void Renderer::DrawLedWall(const FrameInputs& in) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    const int cols = 48, rows = 27;
    const float beat = float(in.beat.beat_phase), bar = float(in.beat.bar_phase);
    const int pattern = int((std::max(0, in.section) + std::max<int64_t>(0, in.beat.bar) / 8) % 6);
    const std::optional<Rgb> lights = LightsColor(in.lights);
    std::vector<float> value(size_t(cols) * rows);
    std::vector<Rgb> color(size_t(cols) * rows);
    // the parts across the wall, for the meters
    std::vector<int> parts;
    for (int part = 0; part < kPartCount; part++) {
        if (in.present[size_t(part)] && part != kBacking) parts.push_back(part);
    }
    if (parts.empty()) parts.push_back(kBacking);
    for (int cy = 0; cy < rows; cy++) {
        for (int cx = 0; cx < cols; cx++) {
            float v = 0;
            const float fx = float(cx) - float(cols) * 0.5f + 0.5f, fy = float(cy) - float(rows) * 0.5f + 0.5f;
            const int group = cx * int(parts.size()) / cols;
            const int part = parts[size_t(group)];
            switch (pattern) {
                case 0: {  // meters: each part's column of lights from the bottom
                    const float level = std::max(in.audio.level[size_t(part)], in.hit[size_t(part)] * 0.9f);
                    v = float(rows - cy) <= level * float(rows) ? 1.0f : 0.0f;
                    break;
                }
                case 1:  // a checkerboard flipping each beat
                    v = float(((cx / 4) + (cy / 4) + int(in.beat.beat)) % 2) * std::pow(1 - beat, 1.5f);
                    break;
                case 2: {  // rings out from the middle, on the kick
                    const float d = std::sqrt(fx * fx + fy * fy);
                    v = Smooth(0.55f, 0.9f, std::sin(d * 0.7f - float(in.t) * 5.0f * m)) *
                        (0.35f + 0.65f * in.kick);
                    break;
                }
                case 3:  // a diagonal sweep across each bar
                    v = Smooth(0.75f, 1.0f, 1 - std::fabs(Fract((float(cx) + float(cy)) / 24.0f - bar) - 0.5f) * 2);
                    break;
                case 4:  // chevrons climbing on the bar
                    v = Fract((std::fabs(fx) + float(cy)) / 9.0f + bar * 2) < 0.3f ? 1.0f : 0.0f;
                    v *= 0.5f + 0.5f * (1 - beat);
                    break;
                default:  // sparkles on the snare and cymbals
                    v = Rand(uint32_t(cx), uint32_t(cy), uint32_t(in.beat.beat * 4 + int64_t(beat * 4))) <
                                0.04f + 0.25f * std::max(in.snare, in.cymbal)
                            ? 1.0f
                            : 0.0f;
                    break;
            }
            const size_t i = size_t(cy) * cols + size_t(cx);
            value[i] = v;
            color[i] = lights ? Mix(*lights, PartColor(p, part), 0.25f)
                              : (pattern == 0 ? PartColor(p, part)
                                              : p.colors[size_t((cx / 12 + std::abs(in.beat.bar)) % 4)]);
        }
    }
    const float cell_w = float(w_) / float(cols), cell_h = float(h_) / float(rows);
    const Rgb off = Mix(p.dark, Rgb{0.05f, 0.05f, 0.05f}, 0.5f);
    for (int y = 0; y < h_; y++) {
        const float gy = (float(y) + 0.5f) / cell_h;
        const int cy = std::min(rows - 1, int(gy));
        const float ly = gy - float(cy) - 0.5f;
        for (int x = 0; x < w_; x++) {
            const float gx = (float(x) + 0.5f) / cell_w;
            const int cx = std::min(cols - 1, int(gx));
            const float lx = gx - float(cx) - 0.5f;
            const float dot = Smooth(0.48f, 0.3f, std::sqrt(lx * lx + ly * ly));
            const size_t i = size_t(cy) * cols + size_t(cx);
            Rgb c = Scale(off, 0.6f + 0.4f * dot);
            Add(c, color[i], value[i] * dot * 0.9f);
            image_[size_t(y) * size_t(w_) + size_t(x)] = c;
        }
    }
}

// An arena screen's bars: eight for each part the song has, in its colour,
// their heights its loudness and its notes, from a line a little under the
// middle, with a faint reflection under it and peaks that fall slowly.
void Renderer::DrawSpectrum(const FrameInputs& in, float dt) {
    const Palette& p = *in.palette;
    const float m = Motion(in.intensity);
    std::vector<int> parts;
    for (int part = 0; part < kPartCount; part++) {
        if (in.present[size_t(part)] && part != kBacking) parts.push_back(part);
    }
    const bool mix_only = parts.empty();
    constexpr int kPerPart = 8;
    const int count = mix_only ? 24 : int(parts.size()) * kPerPart;
    if (int(bars_.size()) != count) {
        bars_.assign(size_t(count), 0);
        peaks_.assign(size_t(count), 0);
    }
    const float t = float(in.t);
    for (int i = 0; i < count; i++) {
        float target;
        if (mix_only) {
            // without parts, the mix's lows to highs across
            const float f = float(i) / float(count - 1) * 2;
            const int b = std::min(1, int(f));
            const float level = in.audio.band[size_t(b)] * (1 - (f - float(b))) +
                                in.audio.band[size_t(b + 1)] * (f - float(b));
            target = level * (0.55f + 0.45f * Noise(float(i) * 0.9f, t * 2.2f * m));
        } else {
            const int part = parts[size_t(i / kPerPart)];
            const float shape = 0.45f + 0.55f * Noise(float(i) * 0.8f + float(part) * 11, t * 2.5f * m);
            target = in.audio.level[size_t(part)] * shape + in.hit[size_t(part)] * 0.3f * shape * m;
        }
        target = Clamp01(target);
        float& bar = bars_[size_t(i)];
        bar = target > bar ? bar + (target - bar) * 0.6f : std::max(target, bar - 1.6f * dt);
        float& peak = peaks_[size_t(i)];
        peak = bar > peak ? bar : std::max(bar, peak - 0.35f * dt);
    }
    // the ground
    for (int y = 0; y < h_; y++) {
        const Rgb row = Mix(p.dark, Scale(p.dark, 0.5f), float(y) / float(h_));
        for (int x = 0; x < w_; x++) image_[size_t(y) * size_t(w_) + size_t(x)] = row;
    }
    const float base = 0.64f * float(h_), tall = 0.46f * float(h_);
    const int groups = mix_only ? 1 : int(parts.size());
    const float gap = float(w_) * 0.02f;
    const float span = float(w_) * 0.94f - gap * float(groups - 1);
    const float slot = span / float(count);
    float left = float(w_) * 0.03f;
    for (int i = 0; i < count; i++) {
        if (!mix_only && i > 0 && i % kPerPart == 0) left += gap;
        const int part = mix_only ? kBacking : parts[size_t(i / kPerPart)];
        const Rgb c = mix_only ? p.colors[size_t(i * 4 / count)] : PartColor(p, part);
        const float x0 = left + float(i) * slot + slot * 0.15f, x1 = x0 + slot * 0.7f;
        const float top = base - bars_[size_t(i)] * tall;
        const float peak_y = base - peaks_[size_t(i)] * tall;
        for (int x = std::max(0, int(x0)); x < std::min(w_, int(std::ceil(x1))); x++) {
            for (int y = std::max(0, int(top)); y < std::min(h_, int(base)); y++) {
                const float up = (base - float(y)) / tall;  // brighter toward its top
                Add(image_[size_t(y) * size_t(w_) + size_t(x)], c, 0.35f + 0.55f * up);
            }
            // its reflection, faint and short
            const float reflected = (base - top) * 0.35f;
            for (int y = int(base) + 1; y < std::min(h_, int(base + reflected)); y++) {
                const float down = (float(y) - base) / std::max(1.0f, reflected);
                Add(image_[size_t(y) * size_t(w_) + size_t(x)], c, 0.18f * (1 - down));
            }
            const int py = int(peak_y) - 2;
            if (py >= 0 && py < h_) Add(image_[size_t(py) * size_t(w_) + size_t(x)], Mix(c, Rgb{1, 1, 1}, 0.5f), 0.8f);
        }
    }
}

// What every look gets: the band's overdrive and a broken streak, the venue's
// fog and strobe, the intensity, dimmer with the band in front, the
// highways' and vocals' places dimmed, the fade from the last look, and the
// flash limit.
void Renderer::Finish(const FrameInputs& in, float dt) {
    const float t = float(in.t);
    float gain = Brightness(in.intensity) * (in.band_shown ? 0.75f : 1.0f);
    const float shimmer = in.overdrive ? 0.07f * (0.6f + 0.4f * std::sin(t * 9.0f)) : 0.0f;
    const Rgb overdrive_c{0.55f, 0.85f, 1.0f};  // the game's overdrive blue
    const float grey = 0.6f * in.streak_break;
    float strobe = 0;
    if (in.lights.strobe > 0 && !in.no_flashing && in.intensity != Intensity::kCalm) {
        static constexpr float kHz[] = {0, 3, 5, 8, 12};
        const float hz = kHz[std::clamp(in.lights.strobe, 0, 4)];
        if (Fract(t * hz) < 0.18f) strobe = in.intensity == Intensity::kWild ? 0.4f : 0.2f;
    }
    const float fog = in.lights.fog ? 0.09f : 0.0f;
    const float fade = fade_left_ > 0 ? Clamp01(fade_left_ / kFadeSeconds) : 0.0f;
    const bool fading = fade > 0 && fade_.size() == image_.size();
    if (mask_.size() != image_.size()) {
        // the vocals' lane along the top, and the highways up from the bottom
        mask_.resize(image_.size());
        for (int y = 0; y < h_; y++) {
            const float fy = (float(y) + 0.5f) / float(h_);
            const float lane = 0.8f + 0.2f * Smooth(0.12f, 0.2f, fy);
            const float lower = Smooth(0.22f, 0.45f, fy);
            for (int x = 0; x < w_; x++) {
                const float fx = (float(x) + 0.5f) / float(w_) - 0.5f;
                mask_[size_t(y) * size_t(w_) + size_t(x)] =
                    lane * (1.0f - 0.5f * std::exp(-(fx * fx) / (0.24f * 0.24f)) * lower);
            }
        }
    }
    double luma_sum = 0;
    for (int y = 0; y < h_; y++) {
        for (int x = 0; x < w_; x++) {
            Rgb& c = image_[size_t(y) * size_t(w_) + size_t(x)];
            if (fading) c = Mix(c, fade_[size_t(y) * size_t(w_) + size_t(x)], fade * fade);
            if (grey > 0) {
                const float l = 0.3f * c.r + 0.59f * c.g + 0.11f * c.b;
                c = Scale(Mix(c, Rgb{l, l, l}, grey), 1 - 0.15f * in.streak_break);
            }
            if (shimmer > 0) Add(c, overdrive_c, shimmer);
            if (fog > 0) Add(c, Rgb{0.8f, 0.8f, 0.85f}, fog * Noise(float(x) * 0.02f + t * 0.1f, float(y) * 0.03f));
            if (strobe > 0) Add(c, Rgb{1, 1, 1}, strobe);
            c = Scale(c, gain * mask_[size_t(y) * size_t(w_) + size_t(x)]);
            luma_sum += 0.3 * c.r + 0.59 * c.g + 0.11 * c.b;
        }
    }
    if (fade_left_ > 0) fade_left_ -= dt;
    // the flash limit: the mean brightness rises only so fast
    const float luma = float(luma_sum / double(image_.size()));
    if (in.no_flashing) {
        const float allowed = shown_luma_ + kMaxLumaRise * dt;
        if (luma > allowed && luma > 0) {
            const float k = allowed / luma;
            for (Rgb& c : image_) c = Scale(c, k);
            shown_luma_ = allowed;
        } else {
            shown_luma_ = luma;
        }
    } else {
        shown_luma_ = luma;
    }
}

}
