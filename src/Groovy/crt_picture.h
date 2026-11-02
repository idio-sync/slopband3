#pragma once

// The CRT's picture in 720 x 480 (groovy_protocol.h's kNtsc480i) or 720 x 576
// (kPal576i; crt_video), on the CPU:
// where the game's picture goes in it for each aspect mode and the picture
// size and position settings, the flicker filter and the split into fields
// (as BGR, the relay's bgr24), and the calibration pattern. The GPU only
// scales the game's picture into its place (crt_output.cpp); this is the rest,
// unit-tested.

#include <cstdint>
#include <vector>

namespace band3::groovy {

// NTSC's lines; PAL's kCrtHeightPal. Every function taking `height` takes either.
inline constexpr uint32_t kCrtWidth = 720, kCrtHeight = 480, kCrtHeightPal = 576;

enum class CrtAspect : uint8_t {
    // songs (crt_layout.h) and menus (crt_menu_layout.h) rearranged for 4:3,
    // the centre 4:3 of that picture
    kRelayout,
    // the whole 16:9 picture with bars above and below, as a 360 on a 4:3 TV
    kLetterbox,
    // the centre 4:3 of the 16:9 picture
    kCrop,
    // the whole 16:9 picture squeezed into 4:3, for a 16:9 CRT
    kAnamorphic,
};
// "relayout", "letterbox", "crop", "anamorphic"; false for anything else
bool ParseCrtAspect(const char* text, CrtAspect& out);
const char* CrtAspectName(CrtAspect a);

// The picture's size (80..100 % of the raster) and position (pixels across,
// field lines down), as the relay's picture_h_size and the rest
// (internal/config/picture.go): shrunk, centred, moved; even sizes, and an
// even top line interlaced, so both fields get the same lines.
struct PictureGeometry {
    double h_size = 100, v_size = 100;
    int h_offset = 0, v_offset = 0;
};
inline constexpr double kMinPictureSize = 80, kMaxPictureSize = 100;
inline constexpr int kMaxPictureHOffset = 72, kMaxPictureVOffset = 28;

// pixels and whole-frame lines; may reach past the raster
struct CrtRect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const CrtRect&) const = default;
};
CrtRect PictureRect(const PictureGeometry& g, uint32_t out_w = kCrtWidth,
                    uint32_t out_h = kCrtHeight, bool interlaced = true);

// What the GPU scales: `src`, a part of the game's picture (u and v, 0..1),
// into `dst` of the raster, the rest black
struct CrtPlacement {
    float src[4] = {0, 0, 1, 1};  // u0 v0 u1 v1
    CrtRect dst;
};
// The game's picture is `pic_w` x `pic_h`: 16:9, or wider or taller with
// native_fill_window, its 16:9 frame in the middle. Crop takes its middle 4:3,
// relayout its middle `relayout_shape` (4:3, a little wider for the title,
// crt_menu_layout.h); letterbox and anamorphic its middle 16:9.
CrtPlacement PlaceCrtPicture(CrtAspect aspect, const PictureGeometry& g, uint32_t pic_w = 1280,
                             uint32_t pic_h = 720, uint32_t height = kCrtHeight,
                             double relayout_shape = 4.0 / 3.0);

// the flicker filter's vertical weights over the 480 lines
enum class FlickerFilter : uint8_t { kOff, kLight, kFull };
bool ParseFlickerFilter(const char* text, FlickerFilter& out);

// One field of a kCrtWidth x `height` RGBA picture (R in the low byte):
// lines `field`, field + 2, ..., each filtered with the lines above and below
// it (off: none; light 1-6-1; full 1-2-1), as B G R into `bgr` (resized to
// 720 x height / 2 x 3)
void PackField(const uint32_t* rgba, uint8_t field, FlickerFilter filter,
               std::vector<uint8_t>& bgr, uint32_t height = kCrtHeight);

// The relay's calibration pattern (internal/calibration/pattern.go) in the
// picture's place: black, a 16 x 12 grid, the 95 % (yellow) and 90 % (cyan)
// safe areas, a centre cross, an ellipse and a white border; RGBA, the
// raster's size (kCrtWidth x `height`)
void CalibrationPattern(const PictureGeometry& g, std::vector<uint32_t>& rgba,
                        uint32_t height = kCrtHeight);

}  // namespace band3::groovy
