#include "crt_picture.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace band3::groovy {

bool ParseCrtAspect(const char* text, CrtAspect& out) {
    static const struct {
        const char* name;
        CrtAspect value;
    } kNames[] = {{"relayout", CrtAspect::kRelayout},
                  {"letterbox", CrtAspect::kLetterbox},
                  {"crop", CrtAspect::kCrop},
                  {"anamorphic", CrtAspect::kAnamorphic}};
    for (const auto& n : kNames) {
        if (text && std::strcmp(text, n.name) == 0) {
            out = n.value;
            return true;
        }
    }
    return false;
}

const char* CrtAspectName(CrtAspect a) {
    switch (a) {
        case CrtAspect::kRelayout: return "relayout";
        case CrtAspect::kLetterbox: return "letterbox";
        case CrtAspect::kCrop: return "crop";
        default: return "anamorphic";
    }
}

bool ParseFlickerFilter(const char* text, FlickerFilter& out) {
    if (!text) return false;
    if (std::strcmp(text, "off") == 0) out = FlickerFilter::kOff;
    else if (std::strcmp(text, "light") == 0) out = FlickerFilter::kLight;
    else if (std::strcmp(text, "full") == 0) out = FlickerFilter::kFull;
    else return false;
    return true;
}

namespace {

int EvenAtLeast(double x, int floor) {
    return std::max(int(std::lround(x / 2)) * 2, floor);
}

}  // namespace

CrtRect PictureRect(const PictureGeometry& g, uint32_t out_w, uint32_t out_h, bool interlaced) {
    const double hs = std::clamp(g.h_size, kMinPictureSize, kMaxPictureSize);
    const double vs = std::clamp(g.v_size, kMinPictureSize, kMaxPictureSize);
    const int ho = std::clamp(g.h_offset, -kMaxPictureHOffset, kMaxPictureHOffset);
    const int vo = std::clamp(g.v_offset, -kMaxPictureVOffset, kMaxPictureVOffset);
    const int ow = int(out_w), oh = int(out_h);
    const int w = std::min(EvenAtLeast(ow * hs / 100, 2), ow);
    const int h = std::min(EvenAtLeast(oh * vs / 100, 2), oh);
    int y = (oh - h) / 2;
    if (interlaced) y &= ~1;
    return {(ow - w) / 2 + ho, y + vo * (interlaced ? 2 : 1), w, h};
}

CrtPlacement PlaceCrtPicture(CrtAspect aspect, bool relayout_ready, const PictureGeometry& g,
                             uint32_t pic_w, uint32_t pic_h, uint32_t height) {
    CrtPlacement p;
    p.dst = PictureRect(g, kCrtWidth, height);
    if (aspect == CrtAspect::kRelayout && !relayout_ready) aspect = CrtAspect::kLetterbox;
    // the picture's middle `shape` (width over height), as u v
    auto middle = [&](double shape) {
        const double a = pic_w && pic_h ? double(pic_w) / double(pic_h) : 16.0 / 9.0;
        const double u = std::min(1.0, shape / a), v = std::min(1.0, a / shape);
        p.src[0] = float((1 - u) / 2);
        p.src[2] = float((1 + u) / 2);
        p.src[1] = float((1 - v) / 2);
        p.src[3] = float((1 + v) / 2);
    };
    middle(aspect == CrtAspect::kRelayout || aspect == CrtAspect::kCrop ? 4.0 / 3.0 : 16.0 / 9.0);
    switch (aspect) {
        case CrtAspect::kRelayout:
        case CrtAspect::kCrop: break;
        case CrtAspect::kLetterbox: {
            // 16:9 across a 4:3 picture is 3/4 of its height; even, and on
            // an even line, so both fields have it alike
            const int h = std::max(2, int(std::lround(p.dst.h * 0.75 / 2)) * 2);
            int top = (p.dst.h - h) / 2;
            top &= ~1;
            p.dst.y += top;
            p.dst.h = h;
            break;
        }
        case CrtAspect::kAnamorphic: break;
    }
    return p;
}

void PackField(const uint32_t* rgba, uint8_t field, FlickerFilter filter,
               std::vector<uint8_t>& bgr, uint32_t height) {
    const uint32_t w = kCrtWidth, h = height, lines = h / 2;
    bgr.resize(size_t(w) * lines * 3);
    // weights above, at, below; their sum a power of two
    int above = 0, at = 1, shift = 0;
    if (filter == FlickerFilter::kLight) above = 1, at = 6, shift = 3;
    else if (filter == FlickerFilter::kFull) above = 1, at = 2, shift = 2;
    uint8_t* out = bgr.data();
    for (uint32_t l = 0; l < lines; l++) {
        const uint32_t y = 2 * l + (field & 1);
        const uint32_t* row = rgba + size_t(y) * w;
        if (!above) {
            for (uint32_t x = 0; x < w; x++, out += 3) {
                const uint32_t c = row[x];
                out[0] = uint8_t(c >> 16);
                out[1] = uint8_t(c >> 8);
                out[2] = uint8_t(c);
            }
            continue;
        }
        // the picture's edge lines repeat past it
        const uint32_t* up = rgba + size_t(y ? y - 1 : y) * w;
        const uint32_t* down = rgba + size_t(y + 1 < h ? y + 1 : y) * w;
        const int round = 1 << (shift - 1);
        for (uint32_t x = 0; x < w; x++, out += 3) {
            const uint32_t a = up[x], b = row[x], c = down[x];
            for (int k = 0; k < 3; k++) {
                const int s = 8 * (2 - k);  // B, G, R
                const int v = (int(a >> s & 0xff) + int(c >> s & 0xff)) * above +
                              int(b >> s & 0xff) * at;
                out[k] = uint8_t((v + round) >> shift);
            }
        }
    }
}

void CalibrationPattern(const PictureGeometry& g, std::vector<uint32_t>& rgba,
                        uint32_t height) {
    const int W = int(kCrtWidth), H = int(height);
    rgba.assign(size_t(W) * H, 0xff000000u);
    const CrtRect r = PictureRect(g, kCrtWidth, height);
    auto rgb = [](int R, int G, int B) {
        return 0xff000000u | uint32_t(B) << 16 | uint32_t(G) << 8 | uint32_t(R);
    };
    const uint32_t white = rgb(235, 235, 235), grid = rgb(112, 112, 112);
    const uint32_t action_safe = rgb(235, 200, 0), title_safe = rgb(0, 200, 235);
    auto fill = [&](int x, int y, int w, int h, uint32_t c) {
        const int x0 = std::max(x, 0), y0 = std::max(y, 0);
        const int x1 = std::min(x + w, W), y1 = std::min(y + h, H);
        for (int yy = y0; yy < y1; yy++)
            for (int xx = x0; xx < x1; xx++) rgba[size_t(yy) * W + xx] = c;
    };
    // a line's width: 2 pixels, and 2 lines interlaced so each field has one
    const int line_w = 2, line_h = 2;
    auto px = [&](double f) { return r.x + int(f * r.w + 0.5); };
    auto py = [&](double f) { return r.y + int(f * r.h + 0.5); };
    auto vline = [&](int x, int y0, int y1, uint32_t c) { fill(x - line_w / 2, y0, line_w, y1 - y0, c); };
    auto hline = [&](int y, int x0, int x1, uint32_t c) { fill(x0, y - line_h / 2, x1 - x0, line_h, c); };
    auto box = [&](double inset, uint32_t c) {
        const int x0 = px(inset), y0 = py(inset), x1 = px(1 - inset), y1 = py(1 - inset);
        fill(x0, y0, line_w, y1 - y0, c);
        fill(x1 - line_w, y0, line_w, y1 - y0, c);
        fill(x0, y0, x1 - x0, line_h, c);
        fill(x0, y1 - line_h, x1 - x0, line_h, c);
    };
    constexpr int kCols = 16, kRows = 12;
    for (int i = 1; i < kCols; i++) vline(px(double(i) / kCols), r.y, r.y + r.h, grid);
    for (int j = 1; j < kRows; j++) hline(py(double(j) / kRows), r.x, r.x + r.w, grid);
    box(0.025, action_safe);
    box(0.05, title_safe);
    vline(px(0.5), py(0.5 - 2.0 / kRows), py(0.5 + 2.0 / kRows), white);
    hline(py(0.5), px(0.5 - 2.0 / kCols), px(0.5 + 2.0 / kCols), white);
    // the ellipse: 0.3 of the width and 0.4 of the height across its radii
    const double cx = r.x + 0.5 * r.w, cy = r.y + 0.5 * r.h, rx = 0.3 * r.w, ry = 0.4 * r.h;
    auto inside = [&](double x, double y, double ax, double ay) {
        if (ax <= 0 || ay <= 0) return false;
        const double dx = (x - cx) / ax, dy = (y - cy) / ay;
        return dx * dx + dy * dy <= 1;
    };
    for (int y = std::max(int(cy - ry) - 1, 0); y < std::min(int(cy + ry) + 2, H); y++)
        for (int x = std::max(int(cx - rx) - 1, 0); x < std::min(int(cx + rx) + 2, W); x++) {
            const double fx = x + 0.5, fy = y + 0.5;
            if (inside(fx, fy, rx, ry) && !inside(fx, fy, rx - line_w, ry - line_h))
                rgba[size_t(y) * W + x] = white;
        }
    box(0, white);
}

}  // namespace band3::groovy
