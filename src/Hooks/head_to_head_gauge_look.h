#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "src/Hooks/head_to_head_gauge.h"
#include "src/Net/album_art.h"
#include "src/Net/milo.h"
#include "src/Net/song_pick_qr_model.h"

// Head to Head's gauge, how it looks (docs/superpowers/specs/2026-11-19-head-to-head-gauge-design.md,
// "The look"), apart from ImGui so the unit tests reach it: the mockup's
// colours and gradients, its lettering set in RB3's own font (the readouts'
// pentatonic_outline: white letters in a black outline) with the gold tint and
// the drop shadows baked in, and the ends' names fitted so they never meet.
// head_to_head_gauge_dialog.cpp draws with them.

namespace band3::head_to_head::gauge {

// Colours ------------------------------------------------------------------------
//
// packed as ImGui's IM_COL32: 0xAABBGGRR

constexpr uint32_t Colour(uint32_t rgb, float alpha = 1.0f) {
    const uint32_t a = uint32_t(alpha * 255.0f + 0.5f);
    return (a << 24) | ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}
inline constexpr uint32_t kClear = 0;

// a colour's alpha times `alpha` (0..1)
uint32_t Faded(uint32_t colour, float alpha);
// `a` to `b`, `t` 0..1, each channel straight
uint32_t Mix(uint32_t a, uint32_t b, float t);

// A gradient: its stops in order, `at` 0..1 along it, CSS's way (before the
// first stop its colour, after the last the last's)
struct Stop {
    float at = 0;
    uint32_t colour = 0;
};
uint32_t GradientAt(std::span<const Stop> stops, float t);

// The mockup's (its CSS, .gauge onward), top to bottom where vertical
// the chrome: the tube's bezel, the centre tick, the gems' rims
inline constexpr std::array<Stop, 6> kChrome{{{0.00f, Colour(0xffffff)},
                                              {0.22f, Colour(0xd9dde3)},
                                              {0.48f, Colour(0x8d939c)},
                                              {0.58f, Colour(0xf2f4f7)},
                                              {0.78f, Colour(0xb7bcc4)},
                                              {1.00f, Colour(0x5b6068)}}};
// the needle's ring (160deg in the mockup, drawn top to bottom)
inline constexpr std::array<Stop, 5> kNeedleChrome{{{0.00f, Colour(0xffffff)},
                                                    {0.30f, Colour(0xc4c9d1)},
                                                    {0.50f, Colour(0x6f757e)},
                                                    {0.62f, Colour(0xf5f7fa)},
                                                    {1.00f, Colour(0x858b94)}}};
inline constexpr uint32_t kNeedleRim = Colour(0xe6a21a);
// the tube's channel of very dark blue glass
inline constexpr std::array<Stop, 3> kGlass{
    {{0.00f, Colour(0x010210)}, {0.55f, Colour(0x060c33)}, {1.00f, Colour(0x0d1a5a)}}};
// the faint step lines in it
inline constexpr std::array<Stop, 3> kStep{
    {{0.00f, Colour(0xa0c8ff, 0)}, {0.50f, Colour(0xa0c8ff, 0.22f)}, {1.00f, Colour(0xa0c8ff, 0)}}};
// the gloss across the top of the glass
inline constexpr std::array<Stop, 2> kGloss{{{0.00f, Colour(0xffffff, 0.55f)}, {1.00f, Colour(0xffffff, 0.04f)}}};
// each side's fill, lit from inside (kLeft blue, kRight orange), and its glow
inline constexpr std::array<std::array<Stop, 4>, 2> kFill{{
    {{{0.00f, Colour(0xecf8ff)}, {0.28f, Colour(0x7fd0ff)}, {0.60f, Colour(0x2f95ff)}, {1.00f, Colour(0x0e55cc)}}},
    {{{0.00f, Colour(0xfff1c4)}, {0.30f, Colour(0xffbe4a)}, {0.62f, Colour(0xf5861a)}, {1.00f, Colour(0x9c4300)}}},
}};
inline constexpr std::array<uint32_t, 2> kFillGlow{Colour(0x5ab8ff), Colour(0xffa030)};
inline constexpr std::array<float, 2> kFillGlowBlur{0.6f, 0.5f};  // units of 1% of the frame
// the needle's glass, a radial gradient from 50% across, 70% down: plain blue
// at the centre, else the leader's colour (kLeft, kRight)
inline constexpr std::array<Stop, 3> kNeedleGlassCentre{
    {{0.00f, Colour(0x3f86ff)}, {0.45f, Colour(0x1640b5)}, {1.00f, Colour(0x061454)}}};
inline constexpr std::array<std::array<Stop, 3>, 2> kNeedleGlass{{
    {{{0.00f, Colour(0x8fd0ff)}, {0.45f, Colour(0x2f86ff)}, {1.00f, Colour(0x0a2f8f)}}},
    {{{0.00f, Colour(0xffe08a)}, {0.45f, Colour(0xff9a1f)}, {1.00f, Colour(0x8a3a00)}}},
}};
// a highlight's white, fading down
inline constexpr std::array<Stop, 2> kHighlight{{{0.00f, Colour(0xffffff, 0.85f)}, {1.00f, Colour(0xffffff, 0)}}};
// each side's gem, and its glow as it plays
inline constexpr std::array<std::array<Stop, 3>, 2> kGem{{
    {{{0.00f, Colour(0x8fd0ff)}, {0.45f, Colour(0x2f7fe0)}, {1.00f, Colour(0x0b2f80)}}},
    {{{0.00f, Colour(0xffe0a0)}, {0.45f, Colour(0xf08a1d)}, {1.00f, Colour(0x8a3a00)}}},
}};
inline constexpr std::array<uint32_t, 2> kGemGlow{Colour(0x4aa3ff), Colour(0xffa030)};
// the flash at a turn's end, out from its centre (the ellipse's radii at 1)
inline constexpr std::array<Stop, 3> kFlashLight{
    {{0.00f, Colour(0xffffff)}, {0.40f, Colour(0xffe696, 0.5f)}, {0.70f, Colour(0xffe696, 0)}}};
// the gold lettering, pale gold to orange down the line
inline constexpr std::array<Stop, 4> kGold{{{0.00f, Colour(0xfffbe0)},
                                            {0.35f, Colour(0xffe066)},
                                            {0.70f, Colour(0xffb52a)},
                                            {1.00f, Colour(0xf08a12)}}};

// Lettering --------------------------------------------------------------------------
//
// RB3's pentatonic_outline (as the accuracy and score readouts beside the
// highways), read from the game's ui/resource/fonts/gen/ as song_pick_qr
// reads Pentatonic. Its texture is white letters in a black outline, so a
// tint colours the letters and leaves the outline black.

inline constexpr char kFontPath[] = "ui/resource/fonts/gen/pentatonic_outline.milo_xbox";

// where the letters' baseline is down the font's cell (pentatonic_outline's
// capitals sit from 0.15 to 0.82 of it), for lining up two sizes as CSS's
// align-items: baseline does
inline constexpr float kBaseline = 0.82f;

// the head line's and the ends' letter spacing, in em (the mockup's)
inline constexpr float kTitleTracking = 0.02f, kSubTracking = 0.03f, kPlayingTracking = 0.04f;

// a line of text set `px` tall (the font's cell), letters `tracking` em apart
// beyond the font's own spacing
song_pick_qr::Line SetLine(const milo::Font& font, std::string_view text, float px, float tracking,
                           int texture_w, int texture_h);

// A picture of a line, straight (not premultiplied) RGBA, top row first;
// `pad` pixels of room around the letters themselves (for the shadows)
struct TextImage {
    int width = 0, height = 0, pad = 0;
    std::vector<uint8_t> rgba;
};

// a laid-out line drawn `height` pixels tall from the font's texture, keeping
// its colours (the outline), each pixel the average over the texels it
// covers, as song_pick_qr's Rasterize does its alpha
TextImage RasterizeRgba(const song_pick_qr::Line& line, const http::Image& texture, int height);

// the letters' colours times a gradient down the line (the outline stays black)
void TintRows(TextImage& image, std::span<const Stop> stops);

// The HUD's dark drop shadows: each `dy` pixels down, blurred `blur` pixels
// (CSS's blur radius: a Gaussian of half that), at `alpha`. The image grows
// by the room they need each side (`pad`), the letters over them.
struct Shadow {
    float dy = 0, blur = 0, alpha = 0;
};
TextImage WithShadows(const TextImage& image, std::span<const Shadow> shadows);

// The ends' text: each side's name, cut with ".." where it must be, and the
// size the names (and PLAYING) are set at, `scale` times their own. `measure`
// is a line's width in frame pixels at a size. The two ends' lettering (the
// name, and gap and PLAYING on the playing side) shrinks together as
// NameScale says, and where that's not enough the longer name is cut until
// they fit.
using Measure = std::function<float(std::string_view text, float px, float tracking)>;
struct Ends {
    std::array<std::string, 2> names;
    float scale = 1;
};
inline constexpr char kPlaying[] = "PLAYING";
Ends FitEnds(const Layout& layout, const std::array<std::string, 2>& names, int playing, const Measure& measure);

// The head line's gold text where it would run into the title (a long
// leader's name): shrunk to kMinNameScale, then the name before " +" cut.
// `room` is the width it has in frame pixels.
struct Fitted {
    std::string text;
    float scale = 1;
};
Fitted FitSub(std::string_view sub, float px, float room, const Measure& measure);

}  // namespace band3::head_to_head::gauge
