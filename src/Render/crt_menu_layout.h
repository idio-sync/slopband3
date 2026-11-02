#pragma once

// The CRT output's menus laid out for 4:3 (crt_aspect relayout), by hand, a
// screen at a time. RB3's menus are drawn for 16:9 alone, but each row, label,
// icon and bar is a draw of its own, so a screen's pieces can be put where a
// 4:3 picture wants them, in the CRT's view only. A screen's layout says where
// each draw goes from where it is in the 16:9 picture: text and art keep their
// shape, flat bars and panels stretch. The picture's middle 4:3 is what's shown
// (kMiddleU0 .. kMiddleU1), within the safe area of crt_safe_area's default,
// and what's behind the menu is cropped to it. A screen without a layout has
// none here. No GPU here: unit-tested.

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <vector>

#include "src/Render/crt_layout.h"

namespace band3::render::crt {

// the game's 720p picture, which layouts are written in
inline constexpr float kMenuW = 1280, kMenuH = 720;

// x' = kx x + dx, y' = ky y + dy, in the 720p picture
struct MenuMove {
    float kx = 1, ky = 1, dx = 0, dy = 0;
    bool Moved() const { return kx != 1 || ky != 1 || dx != 0 || dy != 0; }
};
// scaled by k, (x, y) put at (nx, ny)
inline MenuMove MenuPut(float k, float x, float y, float nx, float ny) {
    return {k, k, nx - k * x, ny - k * y};
}

// A draw's rectangle in the 720p picture
struct MenuRect {
    float x0, y0, x1, y1;
    float Cx() const { return (x0 + x1) / 2; }
    float Cy() const { return (y0 + y1) / 2; }
    float W() const { return x1 - x0; }
    float H() const { return y1 - y0; }
};
inline MenuRect MenuRectOf(const PictureRect& r) {
    return {r.u0 * kMenuW, r.v0 * kMenuH, r.u1 * kMenuW, r.v1 * kMenuH};
}

// The Music Library (song_select_screen). Its 16:9 picture is a list of rows
// with the title over it, the song's album art and details in a column at the
// right, the buttons' hints under them and the players along the bottom. Here
// the list keeps its width's share of the safe area, its rows further apart
// than its text is scaled so it fills the height, and the column stands beside
// it with its labels and values closer together; the hints and players go
// under them.
namespace song_select {

inline constexpr float kSafeX0 = 208, kSafeX1 = 1072, kSafeY0 = 36;
// the list: x and y across and down, its text at kListK
inline constexpr float kListK = 0.8f, kListRowK = 0.92f;
inline constexpr float kListTop = 118;
inline float ListX(float x) { return kSafeX0 + kListK * (x - 83); }
inline float ListY(float y) { return kListTop + kListRowK * (y - 115); }
// the column beside it
inline constexpr float kColumnX = 873, kArtK = (kSafeX1 - kColumnX) / 320;

// The screen's "view more info" panel is the same UIScreen, laid out its own
// way: the list is up only with its rows' bars, each from the picture's left
// to the column and a row high
inline constexpr int kMinRows = 6;
inline bool IsRowBar(const MenuRect& r) {
    return r.x0 < 1 && r.x1 > 880 && r.x1 < 910 && r.y0 >= 110 && r.y1 <= 615 && r.H() >= 30 &&
           r.H() <= 55;
}

inline MenuMove Layout(const MenuRect& r) {
    const float cx = r.Cx(), cy = r.Cy();
    // across the whole picture: the top band stays as it is
    if (r.W() >= 1150) {
        if (r.y0 >= 640) return MenuPut(0.74f, 51, 641, kSafeX0, 628);
        if (r.y0 >= 570) return MenuPut(1, 0, 601, 0, 575);
        return {};
    }
    // the players, and the hints over them
    if (cy >= 640) return MenuPut(0.74f, 51, 641, kSafeX0, 628);
    if (cy >= 600 && r.H() < 60) return MenuPut(0.8f, 77, 605, kSafeX0, 580);
    if (cx < 896) {
        // the title, and the player's name beside it
        if (cy < 79) {
            if (cx < 600) return MenuPut(0.9f, 70, 29, kSafeX0 - 6, kSafeY0);
            return MenuPut(kListK, 890, 76, ListX(890), 86);
        }
        // the bar of what's listed
        if (cy < 115) return MenuPut(kListK, 0, 79, ListX(0), 88);
        // rows' bars and the scroll bar stretch; the text stands on its row's
        // lines, at its own shape
        if (r.W() >= 600 || r.H() >= 100)
            return {kListK, kListRowK, ListX(0), ListY(0)};
        return {kListK, kListK, ListX(0), ListY(r.y1) - kListK * r.y1};
    }
    // the column: the art and its frame, a panel to the list's foot, then the
    // review, the album, the song's labels left and values right, the rings
    if (r.y0 >= 330 && r.y1 > 700) return {kArtK, 0.81f, kColumnX - kArtK * 902, 228 - 0.81f * 335};
    if (cy < 345) return MenuPut(kArtK, 902, 29, kColumnX, kSafeY0);
    if (cy < 390) return MenuPut(0.64f, 902, 345, kColumnX, 250);
    // the album, as big as the labels unless it's long
    if (cy < 420) {
        const float k = std::min(0.85f, (kSafeX1 - kColumnX) / r.W());
        return MenuPut(k, cx, cy, (kColumnX + kSafeX1) / 2, 296);
    }
    if (cy < 476) {
        if (cx < 1056) return MenuPut(0.85f, 909, 425, kColumnX, 324);
        return MenuPut(0.85f, 1210, 425, kSafeX1, 324);
    }
    return MenuPut(kArtK, 902, 479, kColumnX, 392);
}

}  // namespace song_select

// clip x' = kx x + tx w and so on: `m` for a draw in the whole picture
inline Mat4 MenuClipMove(const MenuMove& m) {
    Mat4 out{};
    for (int i = 0; i < 4; i++) out.m[i][i] = 1;
    out.m[0][0] = m.kx;
    out.m[3][0] = m.kx + 2 * m.dx / kMenuW - 1;
    out.m[1][1] = m.ky;
    out.m[3][1] = 1 - m.ky - 2 * m.dy / kMenuH;
    return out;
}

// the screens with a layout, by their UIScreen names
enum class MenuScreen : uint8_t { kNone, kSongSelect };
inline MenuScreen MenuScreenOf(std::string_view name) {
    return name == "song_select_screen" ? MenuScreen::kSongSelect : MenuScreen::kNone;
}

// Per draw of `fc`, for `screen`: as ApplyRelayout. False for a screen without
// a layout.
inline bool ApplyMenuLayout(const FrameCapture& fc, MenuScreen screen, std::vector<Mat4>& vp,
                            std::vector<uint8_t>& whole) {
    if (screen != MenuScreen::kSongSelect) return false;
    if (fc.post_boundary == FrameCapture::kNoPost) return false;
    // what's drawn that isn't the post-processing's quads or the backdrop
    auto shown = [&](const DrawItem& it, vr::PictureRect& r) {
        if (!DrawnToBackBuffer(it) || it.rect_shader >= 0 || it.draw_mode != kDrawModeNormal)
            return false;
        if (!vr::HudDrawRect(fc, it, r)) return false;
        return r.u1 - r.u0 < vr::kHudFull || r.v1 - r.v0 < vr::kHudFull;
    };
    int rows = 0;
    for (size_t d = fc.post_boundary; d < fc.draws.size(); d++) {
        vr::PictureRect r;
        if (shown(fc.draws[d], r) && song_select::IsRowBar(MenuRectOf(r))) rows++;
    }
    if (rows < song_select::kMinRows) return false;
    vp.resize(fc.draws.size());
    whole.assign(fc.draws.size(), 0);
    for (size_t d = 0; d < fc.draws.size(); d++) vp[d] = fc.draws[d].view_proj;
    for (size_t d = fc.post_boundary; d < fc.draws.size(); d++) {
        const DrawItem& it = fc.draws[d];
        vr::PictureRect r;
        if (!shown(it, r)) continue;
        const MenuMove move = song_select::Layout(MenuRectOf(r));
        if (!move.Moved()) continue;
        vp[d] = freecam::Mul(it.view_proj, MenuClipMove(move));
        whole[d] = 1;
    }
    return true;
}

}  // namespace band3::render::crt
