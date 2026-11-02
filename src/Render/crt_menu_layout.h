#pragma once

// The CRT output's menus laid out for 4:3 (crt_aspect relayout). RB3's menus
// are drawn for 16:9 alone, but each row, label, icon and bar is a draw of its
// own, so a screen's pieces can be put where a 4:3 picture wants them, in the
// CRT's view and a 4:3 window's (aspect_model.h's RelaidWindow), the 16:9
// window's untouched. What's behind the menu is cropped to the picture's middle
// 4:3 (kMiddleU0 .. kMiddleU1); the pieces go within the safe area of
// crt_safe_area's default, each from where it is in the 16:9 picture, text and
// art keeping their shape, flat bars and panels stretching:
//   any screen: Fit, every piece scaled alike about the middle
//   the song lists: song_select::Layout, by hand
//   a menu down the left over a scene: LeftMenu, the menu large
//   the title (over the city): Title, its logo part of the scene
// and on all of them a player's card goes with whatever its panel opens to
// (each player has a camera), the cards along the bottom. No GPU here:
// unit-tested.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

#include "src/Render/crt_layout.h"

namespace band3::render::crt {

// the game's 720p picture, which layouts are written in
inline constexpr float kMenuW = 1280, kMenuH = 720;
// the safe area of the middle 4:3
inline constexpr float kSafeX0 = 208, kSafeX1 = 1072, kSafeY0 = 36, kSafeY1 = 684;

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

// The players' cards and what's along the bottom with them. A card runs past
// the picture's foot, so scaled down its foot would show: the picture's foot
// goes just below the safe area, where a CRT's edge cuts what's left of it.
inline constexpr float kFooterK = 0.74f, kFooterFoot = 704;
inline MenuMove Footer() { return MenuPut(kFooterK, 51, kMenuH, kSafeX0, kFooterFoot); }

// a band across the whole picture, with `m`'s group: its width as it is, the
// top's and bottom's edge there too
inline constexpr float kBandW = 1150;
inline MenuMove BandOf(const MenuRect& r, const MenuMove& m) {
    if (r.y0 <= 20) {
        const float ky = (m.ky * r.y1 + m.dy) / r.y1;
        return {1, ky, 0, 0};
    }
    if (r.y1 >= kMenuH - 20) {
        const float ky = (kMenuH - (m.ky * r.y0 + m.dy)) / (kMenuH - r.y0);
        return {1, ky, 0, kMenuH * (1 - ky)};
    }
    return {1, m.ky, 0, m.dy};
}

// Any screen: its pieces all scaled alike about the picture's middle, so the
// 16:9 frame's own safe area fills the 4:3 one and nothing is cut
inline constexpr float kFitK = 0.74f;
inline MenuMove Fit(const MenuRect& r) {
    const MenuMove m = MenuPut(kFitK, 640, 360, 640, 360);
    if (r.W() >= kBandW) return r.y0 >= 640 ? Footer() : BandOf(r, m);
    return r.Cy() >= 640 ? Footer() : m;
}

// A dialog over any screen: its panel, this size in the picture's middle, and
// what its camera draws after it, moved as one
inline bool IsDialogPanel(const MenuRect& r) {
    return std::abs(r.x0 - 282) < 12 && std::abs(r.x1 - 998) < 12 && r.H() >= 200;
}
inline MenuMove Dialog() { return MenuPut(0.8f, 640, 340, 640, 330); }

// A menu down the left over a scene (the main menu, the band's, the closet, the
// character creator, the goals): the menu and what's with it large, from the
// safe area's left, anything at the right (the band's badge) against its right,
// and a title too long to clear that smaller where it starts. With `song_header`
// (the part and difficulty's) the song and artist beside the art run across the
// top instead, however long, scaled as one to fit from where the title starts.
inline constexpr float kTitleRoom = 544;
inline constexpr float kSongHeaderK = 0.7f, kSongHeaderX = 224;
inline MenuMove LeftMenu(const MenuRect& r, bool song_header = false) {
    const MenuMove m = MenuPut(0.92f, 61, 360, kSafeX0, 340);
    if (r.W() >= kBandW) return r.y0 >= 640 ? Footer() : BandOf(r, m);
    if (r.Cy() >= 640) return Footer();
    if (song_header && r.y1 <= 125 && r.x0 >= kSongHeaderX - 12) {
        return MenuPut(kSongHeaderK, kSongHeaderX, 76, m.kx * kSongHeaderX + m.dx,
                       m.ky * 76 + m.dy);
    }
    if (r.Cx() >= 720) return MenuPut(0.8f, 1222, 36, kSafeX1, kSafeY0);
    if (r.y1 <= 125 && m.kx * r.W() > kTitleRoom) {
        return MenuPut(kTitleRoom / r.W(), r.x0, r.y1, m.kx * r.x0 + m.dx, m.ky * r.y1 + m.dy);
    }
    return m;
}

// The title (splash_screen): its logo is in the scene behind, so the scene is
// taken wider than 4:3 (TitleShape), enough for the logo to clear a CRT's edge
// without showing as squeezed, and the words beside it come in over it.
inline constexpr double kTitleShape = 1.404;
inline MenuMove Title(const MenuRect& r) {
    // the version, the spinner, the line beside the logo
    if (r.y0 >= 600) return MenuPut(0.6f, 1235, 684, kSafeX1, kSafeY1 - 10);
    if (r.Cx() >= 1090) return MenuPut(0.8f, 1197, 61, kSafeX1, kSafeY0 + 16);
    return MenuPut(0.85f, 1107, 112, kSafeX1 - 20, 100);
}

// The song lists (song_select_screen, and the setlists' with them). The 16:9
// picture is a list of rows with the title over it, the song's album art and
// details in a column at the right, the buttons' hints under them and the
// players along the bottom. Here the list keeps its width's share of the safe
// area, its rows further apart than its text is scaled so it fills the height,
// and the column stands beside it with its labels and values closer together;
// the hints and players go under them.
namespace song_select {

// the list: x and y across and down, its text at kListK
inline constexpr float kListK = 0.8f, kListRowK = 0.96f;
inline constexpr float kListTop = 118;
inline float ListX(float x) { return kSafeX0 + kListK * (x - 83); }
inline float ListY(float y) { return kListTop + kListRowK * (y - 115); }
// the column beside it, down to the list's foot
inline constexpr float kColumnX = 873, kArtK = (kSafeX1 - kColumnX) / 320;
inline constexpr float kPanelTop = 228, kPanelK = 0.854f;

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
    if (r.W() >= kBandW) {
        if (r.y0 >= 640) return Footer();
        if (r.y0 >= 570) return MenuPut(1, 0, 601, 0, 594);
        return {};
    }
    // the players, and the hints over them
    if (cy >= 640) return Footer();
    if (cy >= 600 && r.H() < 60) return MenuPut(0.8f, 77, 605, kSafeX0, 600);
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
        if (r.W() >= 600 || r.H() >= 100) return {kListK, kListRowK, ListX(0), ListY(0)};
        return {kListK, kListK, ListX(0), ListY(r.y1) - kListK * r.y1};
    }
    // the column: the art and its frame, a panel to the list's foot, then the
    // review, the album, the song's labels left and values right, the rings
    if (r.y0 >= 330 && r.y1 > 700)
        return {kArtK, kPanelK, kColumnX - kArtK * 902, kPanelTop - kPanelK * 335};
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
    return MenuPut(kArtK, 902, 479, kColumnX, 400);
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

// the kinds of screen, by their UIScreen names; kFit for the rest
enum class MenuScreen : uint8_t { kFit, kLeftMenu, kPartDifficulty, kTitle };
inline MenuScreen MenuScreenOf(std::string_view name) {
    const auto has = [&](std::string_view part) { return name.find(part) != name.npos; };
    if (name == "splash_screen" || name == "first_time_calibration") return MenuScreen::kTitle;
    if (has("part_difficulty")) return MenuScreen::kPartDifficulty;
    if (has("main_hub") || name == "dx_welcome_screen" || name == "hint_rb3_welcome_screen" ||
        has("manage_band") || has("customize_") || has("charactercreator") ||
        has("practice_sel") || has("training_screen") || has("accomplishment_screen"))
        return MenuScreen::kLeftMenu;
    return MenuScreen::kFit;
}
// the shape of the picture's middle the screen's scene is taken from
inline double MenuShape(MenuScreen s) {
    return s == MenuScreen::kTitle ? kTitleShape : 4.0 / 3.0;
}

// A 4:3 window's slice of the 16:9 frame it's drawn at (aspect_model.h's
// RelaidWindow), as a share of the frame's width, centred: the window's shape
// (5:4 to a little over 4:3), or as much wider as `shape` (MenuShape) is than
// 4:3, squeezed in as the CRT's picture is
inline float WindowSlice(uint32_t frame_w, uint32_t frame_h, uint32_t window_w, uint32_t window_h,
                         double shape) {
    if (!frame_w || !frame_h || !window_w || !window_h) return 1.0f;
    const double window = double(window_w) / double(window_h);
    const double frame = double(frame_w) / double(frame_h);
    return float(std::min(1.0, window * shape / (4.0 / 3.0) / frame));
}

// a card's camera: what it draws (`box`, together) is a slot's width and
// reaches the picture's foot
inline bool IsCardBox(const MenuRect& box) { return box.W() <= 470 && box.y1 >= 715; }

// Per draw of `fc`, for `screen`: as ApplyRelayout.
inline void ApplyMenuLayout(const FrameCapture& fc, MenuScreen screen, std::vector<Mat4>& vp,
                            std::vector<uint8_t>& whole) {
    vp.resize(fc.draws.size());
    whole.assign(fc.draws.size(), 0);
    for (size_t d = 0; d < fc.draws.size(); d++) vp[d] = fc.draws[d].view_proj;
    if (fc.post_boundary == FrameCapture::kNoPost) return;
    // what's drawn that isn't the post-processing's quads or the backdrop, and
    // each camera's together
    struct Shown {
        size_t draw;
        MenuRect rect;
    };
    struct Box {
        uint32_t cam;
        PictureRect rect;
    };
    std::vector<Shown> shown;
    std::vector<Box> boxes;
    int rows = 0;
    for (size_t d = fc.post_boundary; d < fc.draws.size(); d++) {
        const DrawItem& it = fc.draws[d];
        if (!DrawnToBackBuffer(it) || it.rect_shader >= 0 || it.draw_mode != kDrawModeNormal)
            continue;
        PictureRect r;
        if (!vr::HudDrawRect(fc, it, r)) continue;
        if (r.u1 - r.u0 >= vr::kHudFull && r.v1 - r.v0 >= vr::kHudFull) continue;
        const MenuRect m = MenuRectOf(r);
        shown.push_back({d, m});
        if (song_select::IsRowBar(m)) rows++;
        Box* box = nullptr;
        for (Box& b : boxes)
            if (b.cam == it.cam) box = &b;
        if (box) box->rect = vr::Union(box->rect, r);
        else boxes.push_back({it.cam, r});
    }
    const bool list = rows >= song_select::kMinRows;
    bool dialog = false;
    uint32_t dialog_cam = 0;
    for (const Shown& s : shown) {
        const DrawItem& it = fc.draws[s.draw];
        bool card = false;
        for (const Box& b : boxes)
            if (b.cam == it.cam) card = IsCardBox(MenuRectOf(b.rect));
        if (!dialog && IsDialogPanel(s.rect)) {
            dialog = true;
            dialog_cam = it.cam;
        }
        MenuMove move;
        if (card) move = Footer();
        else if (dialog && it.cam == dialog_cam) move = Dialog();
        else if (list) move = song_select::Layout(s.rect);
        else if (screen == MenuScreen::kLeftMenu) move = LeftMenu(s.rect);
        else if (screen == MenuScreen::kPartDifficulty) move = LeftMenu(s.rect, true);
        else if (screen == MenuScreen::kTitle) move = Title(s.rect);
        else move = Fit(s.rect);
        if (!move.Moved()) continue;
        vp[s.draw] = freecam::Mul(it.view_proj, MenuClipMove(move));
        whole[s.draw] = 1;
    }
}

}  // namespace band3::render::crt
