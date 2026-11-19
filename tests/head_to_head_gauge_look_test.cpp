// Checks how Head to Head's gauge looks, apart from ImGui
// (src/Hooks/head_to_head_gauge_look.h): the gradients, the lettering set in
// an outlined font with its colours kept, the gold tint and the drop shadows,
// and the names and gold text fitted so they never run into each other.

#include <doctest/doctest.h>
#include <string>
#include "src/Hooks/head_to_head_gauge_look.h"

using namespace band3::head_to_head::gauge;

namespace {

uint8_t R(uint32_t c) { return uint8_t(c & 0xFF); }
uint8_t G(uint32_t c) { return uint8_t(c >> 8 & 0xFF); }
uint8_t B(uint32_t c) { return uint8_t(c >> 16 & 0xFF); }
uint8_t A(uint32_t c) { return uint8_t(c >> 24); }

// an outlined font of one 10x20 cell: 'A' with its left half black (the
// outline) and its right half white, both opaque; ' ' a clear cell
band3::milo::Font OutlinedFont() {
    band3::milo::Font f;
    f.cell_w = 10;
    f.cell_h = 20;
    f.texture_w = 20;
    f.texture_h = 20;
    f.glyphs = {{'A', 0.0f, 0.0f, 1.0f, 1.0f}, {' ', 0.5f, 0.0f, 1.0f, 1.0f}};
    return f;
}

band3::http::Image OutlinedTexture() {
    band3::http::Image image;
    image.width = 20;
    image.height = 20;
    image.rgba.assign(20 * 20 * 4, 0);
    for (int y = 0; y < 20; y++) {
        for (int x = 0; x < 10; x++) {
            uint8_t* p = &image.rgba[size_t(y * 20 + x) * 4];
            const uint8_t level = x < 5 ? 0 : 255;
            p[0] = p[1] = p[2] = level;
            p[3] = 255;
        }
    }
    return image;
}

const uint8_t* Pixel(const TextImage& image, int x, int y) {
    return &image.rgba[(size_t(y) * size_t(image.width) + size_t(x)) * 4];
}

// a line's width: 0.5 px a character per px of height, plus the tracking
float FakeWidth(std::string_view text, float px, float tracking) {
    return float(text.size()) * px * (0.5f + tracking);
}

}  // namespace

TEST_CASE("colours pack as ImGui's, and gradients run between their stops") {
    const uint32_t c = Colour(0x123456, 0.5f);
    CHECK(R(c) == 0x12);
    CHECK(G(c) == 0x34);
    CHECK(B(c) == 0x56);
    CHECK(A(c) == 128);
    CHECK(A(Faded(Colour(0xffffff), 0.5f)) == 128);
    CHECK(A(Faded(Colour(0xffffff, 0.5f), 0.5f)) == 64);
    const uint32_t mid = Mix(Colour(0x000000), Colour(0xffffff, 0), 0.5f);
    CHECK(R(mid) == 128);
    CHECK(A(mid) == 128);

    // before the first stop, after the last, on and between them
    CHECK(GradientAt(kGlass, -1) == Colour(0x010210));
    CHECK(GradientAt(kGlass, 2) == Colour(0x0d1a5a));
    CHECK(GradientAt(kChrome, 0.48f) == Colour(0x8d939c));
    const uint32_t between = GradientAt(kChrome, 0.53f);  // halfway from 0x8d to 0xf2
    CHECK(R(between) >= 191);
    CHECK(R(between) <= 192);
    CHECK(GradientAt({}, 0.5f) == kClear);
    // the fills run pale to deep in each side's colour
    CHECK(GradientAt(kFill[kLeft], 0) == Colour(0xecf8ff));
    CHECK(GradientAt(kFill[kRight], 1) == Colour(0x9c4300));
}

TEST_CASE("letter spacing adds after every letter") {
    const auto font = OutlinedFont();
    const auto plain = SetLine(font, "AA", 20, 0, 20, 20);
    const auto spaced = SetLine(font, "AA", 20, 0.1f, 20, 20);
    REQUIRE(spaced.glyphs.size() == 2);
    CHECK(spaced.glyphs[0].x == plain.glyphs[0].x);
    CHECK(spaced.glyphs[1].x == doctest::Approx(plain.glyphs[1].x + 2));
    CHECK(spaced.width == doctest::Approx(plain.width + 4));
}

TEST_CASE("the lettering keeps the font's outline, and the gold tints only the letters") {
    const auto font = OutlinedFont();
    const auto texture = OutlinedTexture();
    // drawn at full size: the left half black, the right white, all opaque
    TextImage image = RasterizeRgba(SetLine(font, "A", 20, 0, 20, 20), texture, 20);
    REQUIRE(image.width == 10);
    REQUIRE(image.height == 20);
    CHECK(Pixel(image, 1, 10)[0] == 0);
    CHECK(Pixel(image, 1, 10)[3] == 255);
    CHECK(Pixel(image, 8, 10)[0] == 255);
    CHECK(Pixel(image, 8, 10)[3] == 255);
    // at half size, a pixel over the clear cell after it is clear, not grey
    const TextImage half = RasterizeRgba(SetLine(font, "A ", 10, 0, 20, 20), texture, 10);
    CHECK(half.width == 10);
    CHECK(Pixel(half, 7, 5)[3] == 0);
    // and one over the outline's edge is the two colours averaged, opaque
    CHECK(Pixel(half, 2, 5)[0] > 60);
    CHECK(Pixel(half, 2, 5)[0] < 200);
    CHECK(Pixel(half, 2, 5)[3] == 255);

    TintRows(image, kGold);
    // the letters pale gold at the top, orange at the bottom; the outline black
    CHECK(Pixel(image, 8, 0)[0] == 0xff);
    CHECK(Pixel(image, 8, 0)[2] > 0xc0);
    CHECK(Pixel(image, 8, 19)[2] < 0x30);
    CHECK(Pixel(image, 1, 10)[0] == 0);
    CHECK(Pixel(image, 1, 10)[3] == 255);
}

TEST_CASE("the drop shadows grow the picture and darken below the letters") {
    const auto font = OutlinedFont();
    TextImage image = RasterizeRgba(SetLine(font, "A", 20, 0, 20, 20), OutlinedTexture(), 20);
    const Shadow shadows[2] = {{2, 2, 0.95f}, {0, 6, 0.7f}};
    const TextImage shadowed = WithShadows(image, shadows);
    // room for the farthest: 0 + 1.5 x 6
    CHECK(shadowed.pad == 9);
    CHECK(shadowed.width == 10 + 18);
    CHECK(shadowed.height == 20 + 18);
    // the letters as they were
    CHECK(Pixel(shadowed, 9 + 8, 9 + 10)[0] == 255);
    CHECK(Pixel(shadowed, 9 + 8, 9 + 10)[3] == 255);
    // just below them a dark shadow; far off nothing
    const uint8_t* below = Pixel(shadowed, 9 + 5, 9 + 21);
    CHECK(below[0] == 0);
    CHECK(below[3] > 100);
    CHECK(Pixel(shadowed, 0, 0)[3] < 10);
    // tinting after the shadows tints the letters' rows alone
    TextImage tinted = shadowed;
    TintRows(tinted, kGold);
    CHECK(Pixel(tinted, 9 + 8, 9)[2] > 0xc0);
    CHECK(Pixel(tinted, 9 + 8, 9 + 19)[2] < 0x30);
}

TEST_CASE("the ends: short names as they are, long ones shrunk and then cut") {
    const Layout l = GaugeLayout();
    const Measure measure = FakeWidth;
    const Ends plain = FitEnds(l, {"User", "Player 2"}, kLeft, measure);
    CHECK(plain.scale == 1.0f);
    CHECK(plain.names[kLeft] == "User");
    CHECK(plain.names[kRight] == "Player 2");

    // long enough to shrink, not to cut
    const Ends shrunk = FitEnds(l, {"Abcdefghijklmnopqrstuvwx", "Player 2"}, kRight, measure);
    CHECK(shrunk.scale < 1.0f);
    CHECK(shrunk.scale >= kMinNameScale);
    CHECK(shrunk.names[kLeft] == "Abcdefghijklmnopqrstuvwx");

    // too long for that: the longer is cut, ".." after it, until they fit
    const std::string long_name = "Abcdefghijklmnopqrstuvwxyz Abcdefghijklmnopqrstuvwxyz Abcdefg";
    const Ends cut = FitEnds(l, {long_name, "Player 2"}, kRight, measure);
    CHECK(cut.scale == kMinNameScale);
    CHECK(cut.names[kLeft].size() < long_name.size());
    CHECK(cut.names[kLeft].ends_with(".."));
    CHECK(cut.names[kRight] == "Player 2");
    auto end_w = [&](int side, bool playing) {
        float w = l.gem_w + l.gap + FakeWidth(cut.names[size_t(side)], l.name_px * cut.scale, 0);
        if (playing) w += l.gap * cut.scale + FakeWidth(kPlaying, l.playing_px * cut.scale, kPlayingTracking);
        return w;
    };
    CHECK(end_w(kLeft, false) + end_w(kRight, true) <= l.ends.W() - kEndsGap + 0.01f);
}

TEST_CASE("the gold text: shrunk where it would meet the title, then its name cut") {
    const Measure measure = FakeWidth;
    const Fitted even = FitSub("EVEN", 10, 100, measure);
    CHECK(even.text == "EVEN");
    CHECK(even.scale == 1.0f);
    // 14 characters at 10 px: 74.2 px wide in 60 px of room, shrunk
    const Fitted shrunk = FitSub("PLAYER 2 +2.7%", 10, 60, measure);
    CHECK(shrunk.text == "PLAYER 2 +2.7%");
    CHECK(shrunk.scale == doctest::Approx(60.0 / 74.2).epsilon(0.01));
    // past 60%: the name cut, the lead kept
    const Fitted cut = FitSub("A VERY LONG PLAYER NAME +12.3%", 10, 60, measure);
    CHECK(cut.scale == kMinNameScale);
    CHECK(cut.text.ends_with(".. +12.3%"));
    CHECK(FakeWidth(cut.text, 10 * cut.scale, kSubTracking) <= 60);
}
