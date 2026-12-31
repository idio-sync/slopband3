// Checks src/Render/crt_layout.h, the CRT output's 4:3 relayout of a song:
// where each group of draws goes for one player, two and the vocals' strip
// alone, within the safe area of the 4:3 middle; a frame whose HUD doesn't
// split staying as it is; the clip-space move putting a draw's picture where
// the plan says, from the whole picture or a camera's viewport; the tracks'
// rectangle, read from their cameras and held through a song; and
// crt_menu_layout.h's Music Library.

#include <doctest/doctest.h>

#include <cmath>
#include <initializer_list>
#include <memory>
#include <vector>

#include "src/Render/crt_layout.h"
#include "src/Render/crt_menu_layout.h"
#include "src/Render/free_cam.h"

using namespace band3::render;
using crt::GroupMove;
using vr::PictureRect;

namespace {

vr::HudPieces Pieces(PictureRect meter, PictureRect score, PictureRect top = {},
                     PictureRect rest = {}) {
    vr::HudPieces p;
    p.split = true;
    p.rect[int(vr::HudPiece::kMeter)] = meter;
    p.rect[int(vr::HudPiece::kScore)] = score;
    p.rect[int(vr::HudPiece::kTop)] = top;
    p.rect[int(vr::HudPiece::kRest)] = rest;
    return p;
}

bool Within(const PictureRect& r, const PictureRect& in) {
    const float e = 1e-5f;
    return r.u0 >= in.u0 - e && r.v0 >= in.v0 - e && r.u1 <= in.u1 + e && r.v1 <= in.v1 + e;
}

// where clip point (x, y, w) of a draw in viewport vp of a 1280x720 back
// buffer lands in the picture (u, v), drawn in the whole picture after `m`
void Lands(const Mat4& m, float x, float y, float& u, float& v) {
    const float c[4] = {x, y, 0.5f, 1};
    float out[4] = {};
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) out[j] += c[i] * m.m[i][j];
    u = (out[0] / out[3] + 1) / 2;
    v = (1 - out[1] / out[3]) / 2;
}

// a track camera as one player's: 36.6 degrees across, looking 7 degrees down
// the board from `eye`, in the picture's middle
vr::TrackCamera TrackCam(float eye_y, float eye_z = 22.6f) {
    const float eye[3] = {0, eye_y, eye_z};
    const float target[3] = {0, eye_y + 100, eye_z - 100 * std::tan(7 * 3.14159265f / 180)};
    vr::TrackCamera t;
    t.pose = freecam::LookAt(eye, target);
    const float sx = 1 / std::tan(18.3f * 3.14159265f / 180);
    Mat4 proj{};
    proj.m[0][0] = sx;
    proj.m[2][1] = sx * 16 / 9;
    proj.m[1][2] = proj.m[1][3] = 1;
    proj.m[3][2] = -30;
    t.view_proj = freecam::Mul(freecam::View(t.pose), proj);
    t.viewport[2] = 1280;
    t.viewport[3] = 720;
    t.target_w = 1280;
    t.target_h = 720;
    return t;
}

vr::TrackCams Cams(std::initializer_list<vr::TrackCamera> list) {
    vr::TrackCams out;
    for (const vr::TrackCamera& t : list) out.cams[out.count++] = t;
    return out;
}

}  // namespace

TEST_CASE("the safe area is a share of the 4:3 middle") {
    const PictureRect s = crt::SafeArea(0.9f);
    CHECK(s.u0 == doctest::Approx(0.125 + 0.75 * 0.05));
    CHECK(s.u1 == doctest::Approx(0.875 - 0.75 * 0.05));
    CHECK(s.v0 == doctest::Approx(0.05));
    CHECK(s.v1 == doctest::Approx(0.95));
    const PictureRect all = crt::SafeArea(1.0f);
    CHECK(all.u0 == doctest::Approx(0.125));
    CHECK(all.v1 == doctest::Approx(1.0));
}

TEST_CASE("one player: the track comes up into the safe area, the meter and score in beside it") {
    const PictureRect track{0.3f, 0.1f, 0.7f, 1.0f};
    const vr::HudPieces p = Pieces({0.04f, 0.31f, 0.09f, 0.69f}, {0.77f, 0.2f, 0.98f, 0.39f});
    const crt::RelayoutPlan plan = crt::PlanRelayout(track, p, 0.9f);
    REQUIRE(plan.ready);
    const PictureRect s = crt::SafeArea(0.9f);
    // not scaled or moved across; its bottom at the safe area's
    CHECK(plan.tracks.k == 1);
    CHECK(plan.tracks.du == 0);
    CHECK(plan.tracks.Of(track).v1 == doctest::Approx(s.v1));
    const PictureRect meter = plan.piece[int(vr::HudPiece::kMeter)].Of(p.rect[0]);
    const PictureRect score = plan.piece[int(vr::HudPiece::kScore)].Of(p.rect[1]);
    CHECK(Within(meter, s));
    CHECK(Within(score, s));
    CHECK(meter.u0 == doctest::Approx(s.u0));
    CHECK(score.u1 == doctest::Approx(s.u1));
    // scaled alike both ways
    CHECK(meter.u1 - meter.u0 == doctest::Approx(0.05 * crt::kSideScale));
    CHECK(meter.v1 - meter.v0 == doctest::Approx(0.38 * crt::kSideScale));
    // the score's bottom where it was
    CHECK(score.v1 == doctest::Approx(0.39));
}

TEST_CASE("two players' tracks are scaled to the safe width, centred, within the safe area") {
    const PictureRect tracks{0.05f, 0.1f, 0.95f, 1.0f};
    const vr::HudPieces p = Pieces({0.04f, 0.31f, 0.09f, 0.69f}, {0.77f, 0.25f, 0.98f, 0.39f});
    const crt::RelayoutPlan plan = crt::PlanRelayout(tracks, p, 0.9f);
    REQUIRE(plan.ready);
    const PictureRect t = plan.tracks.Of(tracks);
    const PictureRect s = crt::SafeArea(0.9f);
    CHECK(t.u0 == doctest::Approx(s.u0));
    CHECK(t.u1 == doctest::Approx(s.u1));
    CHECK(t.v1 == doctest::Approx(s.v1));
    CHECK(plan.tracks.k == doctest::Approx((s.u1 - s.u0) / 0.9));
}

TEST_CASE("the vocals' strip alone: scaled to fit, its top in the safe area") {
    const PictureRect strip{0.03f, 0.04f, 0.97f, 0.31f};
    const vr::HudPieces p = Pieces({}, {0.77f, 0.2f, 0.98f, 0.3f}, strip);
    const crt::RelayoutPlan plan = crt::PlanRelayout({}, p, 0.9f);
    REQUIRE(plan.ready);
    const PictureRect s = crt::SafeArea(0.9f);
    const PictureRect top = plan.piece[int(vr::HudPiece::kTop)].Of(strip);
    CHECK(top.u0 == doctest::Approx(s.u0));
    CHECK(top.u1 == doctest::Approx(s.u1));
    CHECK(top.v0 == doctest::Approx(s.v0));
    // the score, which would overlap the strip's moved bottom, goes below it
    const PictureRect score = plan.piece[int(vr::HudPiece::kScore)].Of(p.rect[1]);
    CHECK_FALSE(crt::Overlap(score, top));
    CHECK(score.v0 >= top.v1);
    CHECK(Within(score, s));
}

TEST_CASE("a lyrics line that fits stays where it is") {
    const PictureRect lyrics{0.35f, 0.08f, 0.65f, 0.14f};
    const vr::HudPieces p = Pieces({}, {}, lyrics);
    const crt::RelayoutPlan plan = crt::PlanRelayout({0.3f, 0.2f, 0.7f, 1.0f}, p, 0.9f);
    REQUIRE(plan.ready);
    CHECK_FALSE(plan.piece[int(vr::HudPiece::kTop)].Moved());
}

TEST_CASE("a HUD that doesn't split, or a song with nothing to lay out, isn't relaid") {
    vr::HudPieces p = Pieces({0.04f, 0.31f, 0.09f, 0.69f}, {});
    p.split = false;
    CHECK_FALSE(crt::PlanRelayout({0.3f, 0.1f, 0.7f, 1.0f}, p, 0.9f).ready);
    CHECK_FALSE(crt::PlanRelayout({}, Pieces({0.04f, 0.31f, 0.09f, 0.69f}, {}), 0.9f).ready);
}

TEST_CASE("the rest is moved into the safe area, not scaled") {
    const PictureRect rest{0.0f, 0.6f, 0.1f, 0.7f};
    const crt::RelayoutPlan plan =
        crt::PlanRelayout({0.3f, 0.1f, 0.7f, 1.0f}, Pieces({}, {}, {}, rest), 0.9f);
    const GroupMove& m = plan.piece[int(vr::HudPiece::kRest)];
    CHECK(m.k == 1);
    CHECK(m.Of(rest).u0 == doctest::Approx(crt::SafeArea(0.9f).u0));
    CHECK(m.dv == 0);
}

TEST_CASE("the clip move puts a draw's picture where the plan says") {
    const GroupMove m = crt::MoveAbout(0.8f, 0.5f, 1.0f, 0.5f, 0.95f);
    // a draw in the whole picture
    {
        const Mat4 c = crt::ClipMove(m, 0, 0, 1280, 720, 1280, 720);
        float u, v;
        Lands(c, -1, 1, u, v);  // the picture's top left
        CHECK(u == doctest::Approx(0.8 * 0 + m.du));
        CHECK(v == doctest::Approx(0.8 * 0 + m.dv));
        Lands(c, 0, -1, u, v);  // its bottom middle: the anchor
        CHECK(u == doctest::Approx(0.5));
        CHECK(v == doctest::Approx(0.95));
    }
    // a draw in two players' right viewport (998 wide at 281), now drawn in
    // the whole picture: its left edge is picture u 281/1280 before the move
    {
        const Mat4 c = crt::ClipMove(m, 281, 0, 998, 720, 1280, 720);
        float u, v;
        Lands(c, -1, 0, u, v);
        CHECK(u == doctest::Approx(0.8 * (281.0 / 1280) + m.du));
        CHECK(v == doctest::Approx(0.8 * 0.5 + m.dv));
        Lands(c, 1, 0, u, v);
        CHECK(u == doctest::Approx(0.8 * (1279.0 / 1280) + m.du));
    }
    // unmoved in the whole picture: the identity
    const Mat4 id = crt::ClipMove({}, 0, 0, 1280, 720, 1280, 720);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) CHECK(id.m[i][j] == doctest::Approx(i == j ? 1 : 0));
}

TEST_CASE("one player's track fits as it is: its rails meet the picture's bottom inside the safe width") {
    const PictureRect r = crt::TracksRect(Cams({TrackCam(-91.8f)}));
    CHECK((r.u0 + r.u1) / 2 == doctest::Approx(0.5).epsilon(0.001));
    // captures of real songs: 0.281..0.719
    CHECK(r.u0 == doctest::Approx(0.281).epsilon(0.05));
    CHECK(r.u1 == doctest::Approx(0.719).epsilon(0.05));
    CHECK(r.v1 == doctest::Approx(1));
    CHECK(r.v0 < 0.5f);
    const vr::HudPieces p = Pieces({0.04f, 0.31f, 0.09f, 0.69f}, {0.77f, 0.2f, 0.98f, 0.39f});
    CHECK(crt::PlanRelayout(r, p, 0.9f).tracks.k == 1);
}

TEST_CASE("Blitz's one camera may be over another part's road: the played one is in the middle") {
    const PictureRect rest = crt::TracksRect(Cams({TrackCam(-91.8f)}));
    // a move along the camera's x, as blitz_road.cpp draws the parts beside
    for (const float roads : {-3.0f, 1.0f, 3.0f}) {
        vr::TrackCamera t = TrackCam(-91.8f);
        Mat4 aside{};
        for (int i = 0; i < 4; i++) aside.m[i][i] = 1;
        aside.m[3][0] = roads * 20;
        t.view_proj = freecam::Mul(aside, t.view_proj);
        const PictureRect r = crt::TracksRect(Cams({t}));
        CHECK(r.u0 == doctest::Approx(rest.u0));
        CHECK(r.u1 == doctest::Approx(rest.u1));
        CHECK(r.v0 == doctest::Approx(rest.v0));
    }
}

TEST_CASE("a camera flying along the board keeps the tracks' width") {
    // RB3's cameras go past the board's near end, and past the strikeline
    const PictureRect rest = crt::TracksRect(Cams({TrackCam(-91.8f)}));
    for (const float eye_y : {-67.8f, -6.2f, 146.9f}) {
        const PictureRect r = crt::TracksRect(Cams({TrackCam(eye_y)}));
        CHECK(r.u0 == doctest::Approx(rest.u0));
        CHECK(r.u1 == doctest::Approx(rest.u1));
        CHECK(r.v1 == doctest::Approx(rest.v1));
    }
}

TEST_CASE("a camera level with the board isn't a track's") {
    // captures of real songs have one, at eye y -768: its rails stay on the
    // horizon, and never reach the picture's bottom
    vr::TrackCamera level = TrackCam(-768, 0);
    const float eye[3] = {0, -768, 0}, ahead[3] = {0, 0, 0};
    level.pose = freecam::LookAt(eye, ahead);
    Mat4 proj{};
    proj.m[0][0] = 3;
    proj.m[2][1] = 5;
    proj.m[1][2] = proj.m[1][3] = 1;
    level.view_proj = freecam::Mul(freecam::View(level.pose), proj);
    CHECK(crt::TracksRect(Cams({level})).Empty());
    const PictureRect track = crt::TracksRect(Cams({TrackCam(-91.8f)}));
    // nor does it make one track two
    const PictureRect both = crt::TracksRect(Cams({level, TrackCam(-91.8f)}));
    CHECK(both.u0 == doctest::Approx(track.u0));
    CHECK(both.u1 == doctest::Approx(track.u1));
}

TEST_CASE("two tracks take their viewports' width, so they stay clear of the score") {
    // two players' viewports, 998 wide at 0 and at 281
    vr::TrackCamera left = TrackCam(-104.3f, 26.3f), right = left;
    left.viewport[2] = right.viewport[2] = 998;
    right.viewport[0] = 281;
    const PictureRect one = crt::TracksRect(Cams({left}));
    const PictureRect both = crt::TracksRect(Cams({left, right}));
    CHECK(both.u0 == doctest::Approx(0));
    CHECK(both.u1 == doctest::Approx(1279.0 / 1280));
    CHECK(both.v0 == doctest::Approx(one.v0));
    CHECK(both.v1 == doctest::Approx(one.v1));
    CHECK(crt::TracksRect({}).Empty());
}

TEST_CASE("the tracks' rectangle grows at once and lets go after twice the hold") {
    crt::CrtLayoutHold hold;
    const PictureRect a{0.4f, 0.2f, 0.6f, 1.0f}, b{0.3f, 0.1f, 0.7f, 1.0f};
    CHECK(hold.Hold(a, 0).u0 == doctest::Approx(0.4));
    CHECK(hold.Hold(b, 1).u0 == doctest::Approx(0.3));
    // b still held well after it's gone
    CHECK(hold.Hold(a, vr::kHudHoldSeconds + 1).u0 == doctest::Approx(0.3));
    CHECK(hold.Hold(a, 2 * vr::kHudHoldSeconds + 2).u0 == doctest::Approx(0.4));
}

TEST_CASE("the menus' clip move puts a draw's picture where its move says") {
    const crt::MenuMove m{0.8f, 0.92f, 208, 118};
    const Mat4 c = crt::MenuClipMove(m);
    float u, v;
    Lands(c, -1, 1, u, v);
    CHECK(u == doctest::Approx(208.0 / 1280));
    CHECK(v == doctest::Approx(118.0 / 720));
    Lands(c, 1, -1, u, v);
    CHECK(u == doctest::Approx((208.0 + 0.8 * 1280) / 1280));
    CHECK(v == doctest::Approx((118.0 + 0.92 * 720) / 720));
}

TEST_CASE("the Music Library's pieces land in the 4:3 safe area, text keeping its shape") {
    using crt::MenuRect;
    auto put = [](const MenuRect& r) {
        const crt::MenuMove m = crt::song_select::Layout(r);
        return MenuRect{m.kx * r.x0 + m.dx, m.ky * r.y0 + m.dy, m.kx * r.x1 + m.dx,
                        m.ky * r.y1 + m.dy};
    };
    auto safe = [&](const MenuRect& r) {
        const MenuRect p = put(r);
        CHECK(p.x0 >= 196);
        CHECK(p.x1 <= 1084);
        CHECK(p.y0 >= 36);
        CHECK(p.y1 <= 690);
    };
    // as a capture of the screen has them: the title, a song, a row's stars
    // and count, the art, the labels and values, the rings, a hint, a player
    for (const MenuRect& r : {MenuRect{70, 29, 531, 90}, MenuRect{90, 572, 608, 601},
                              MenuRect{851, 446, 883, 479}, MenuRect{602, 450, 723, 479},
                              MenuRect{902, 29, 1210, 338}, MenuRect{909, 425, 1011, 443},
                              MenuRect{1171, 425, 1210, 443}, MenuRect{1146, 540, 1210, 601},
                              MenuRect{922, 605, 1088, 626}, MenuRect{954, 677, 1190, 695}})
        safe(r);
    // a row's text is scaled alike both ways, its bar taller than that
    const crt::MenuMove text = crt::song_select::Layout({90, 284, 346, 313});
    CHECK(text.kx == text.ky);
    const crt::MenuMove bar = crt::song_select::Layout({0, 281, 896, 320});
    CHECK(bar.ky > bar.kx);
    // text on a row stands on the line its bar's lands on
    const MenuRect song = put({90, 284, 346, 313}), artist = put({90, 288, 422, 313});
    CHECK(song.y1 == doctest::Approx(artist.y1));
    // a long album fits the column; a short one is as big as the labels
    CHECK(put({902, 382, 1197, 418}).W() <= 1072.5f - crt::song_select::kColumnX);
    CHECK(put({1024, 392, 1088, 407}).W() == doctest::Approx(0.85 * 64));
    // the top band stays
    CHECK_FALSE(crt::song_select::Layout({0, 0, 1280, 115}).Moved());
}

TEST_CASE("the Music Library's list is told by its rows' bars") {
    using crt::song_select::IsRowBar;
    // padded as HudDrawRect's are
    CHECK(IsRowBar({0, 115, 901, 161}));
    CHECK(IsRowBar({0, 562, 901, 611}));
    // the highlight's narrower, the title's bar higher up, the info panel's short
    CHECK_FALSE(IsRowBar({0, 79, 933, 115}));
    CHECK_FALSE(IsRowBar({0, 317, 895, 400}));
    CHECK_FALSE(IsRowBar({70, 200, 900, 240}));
}

TEST_CASE("any screen's pieces fit the 4:3 safe area, its bands keeping their width") {
    const crt::MenuMove m = crt::Fit({70, 200, 1210, 300});
    CHECK(m.kx == m.ky);
    CHECK(m.kx * 70 + m.dx >= crt::kSafeX0 - 12);
    CHECK(m.kx * 1210 + m.dx <= crt::kSafeX1 + 12);
    // the top band keeps its top, its foot with the pieces
    const crt::MenuMove top = crt::Fit({0, 0, 1280, 115});
    CHECK(top.kx == 1);
    CHECK(top.dy == 0);
    CHECK(top.ky * 115 == doctest::Approx(m.ky * 115 + m.dy));
    // the bottom band its foot
    const crt::MenuMove bottom = crt::Fit({0, 600, 1280, 720});
    CHECK(bottom.ky * 720 + bottom.dy == doctest::Approx(720));
}

TEST_CASE("the players' cards go along the bottom, a card's foot off the safe area") {
    const crt::MenuMove card = crt::Footer();
    CHECK(card.kx == card.ky);
    CHECK(card.ky * 720 + card.dy == doctest::Approx(crt::kFooterFoot));
    CHECK(card.kx * 51 + card.dx == doctest::Approx(crt::kSafeX0));
    CHECK(card.kx * 1210 + card.dx <= crt::kSafeX1);
    // a card, however far its panel's open, and not a screen's own draws
    CHECK(crt::IsCardBox({70, 640, 352, 720}));
    CHECK(crt::IsCardBox({70, 340, 352, 720}));
    CHECK_FALSE(crt::IsCardBox({0, 0, 1280, 720}));
    CHECK_FALSE(crt::IsCardBox({70, 100, 352, 500}));
}

TEST_CASE("a menu down the left is large, and clears the band's badge") {
    const crt::MenuMove row = crt::LeftMenu({70, 202, 320, 252});
    CHECK(row.kx == doctest::Approx(0.92));
    CHECK(row.kx * 61 + row.dx == doctest::Approx(crt::kSafeX0));
    const crt::MenuMove badge = crt::LeftMenu({832, 36, 1222, 115});
    CHECK(badge.kx * 1222 + badge.dx == doctest::Approx(crt::kSafeX1));
    // a long title stops short of it, starting where the short ones do
    const crt::MenuRect title{70, 40, 730, 100};
    const crt::MenuMove t = crt::LeftMenu(title);
    CHECK(t.kx * title.W() == doctest::Approx(crt::kTitleRoom));
    CHECK(t.kx * 70 + t.dx == doctest::Approx(row.kx * 70 + row.dx));
}

TEST_CASE("the part and difficulty's song and artist stay in a line that fits") {
    // the title's end and a long artist's after it, as the screen has them
    const crt::MenuMove title = crt::LeftMenu({224, 36, 760, 76}, true);
    const crt::MenuMove artist = crt::LeftMenu({760, 47, 1000, 76}, true);
    CHECK(title.kx == artist.kx);
    CHECK(title.dx == artist.dx);
    CHECK(title.dy == artist.dy);
    // what fits 16:9's safe area fits here
    CHECK(title.kx * 1210 + title.dx <= crt::kSafeX1);
}

TEST_CASE("a dialog's panel is told by its size") {
    CHECK(crt::IsDialogPanel({282, 148, 998, 544}));
    CHECK(crt::IsDialogPanel({279, 166, 1001, 562}));
    CHECK_FALSE(crt::IsDialogPanel({192, 133, 1069, 554}));
    CHECK_FALSE(crt::IsDialogPanel({282, 148, 998, 200}));
}

TEST_CASE("the title's picture is wider than 4:3, the other screens' 4:3") {
    CHECK(crt::MenuShape(crt::MenuScreenOf("splash_screen")) == crt::kTitleShape);
    CHECK(crt::MenuShape(crt::MenuScreenOf("first_time_calibration")) == crt::kTitleShape);
    CHECK(crt::MenuShape(crt::MenuScreenOf("main_hub_screen")) == doctest::Approx(4.0 / 3.0));
}

TEST_CASE("a 4:3 window shows the 16:9 frame's middle at its shape, the title's wider") {
    // 4:3 of 16:9: three quarters across, 160..1120 of 1280
    CHECK(crt::WindowSlice(1920, 1080, 1440, 1080, 4.0 / 3.0) == doctest::Approx(0.75));
    CHECK(crt::WindowSlice(1280, 720, 960, 720, 4.0 / 3.0) * 1280 == doctest::Approx(960));
    // 5:4 a little less, still holding the layouts' safe area
    const float five_four = crt::WindowSlice(1707, 1024, 1280, 1024, 4.0 / 3.0);
    CHECK(five_four == doctest::Approx(1.25 / (1707.0 / 1024.0)));
    CHECK((0.5f - five_four / 2) * crt::kMenuW <= crt::kSafeX0);
    CHECK((0.5f + five_four / 2) * crt::kMenuW >= crt::kSafeX1);
    // the title as wide as on the CRT, squeezed in
    CHECK(crt::WindowSlice(1920, 1080, 1440, 1080, crt::kTitleShape) ==
          doctest::Approx(crt::kTitleShape / (16.0 / 9.0)));
    // never wider than the frame
    CHECK(crt::WindowSlice(1920, 1080, 1440, 1080, 3.0) == 1.0f);
}

TEST_CASE("a screen goes by its name, the rest fit") {
    CHECK(crt::MenuScreenOf("main_hub_screen") == crt::MenuScreen::kLeftMenu);
    CHECK(crt::MenuScreenOf("hint_rb3_welcome_screen") == crt::MenuScreen::kLeftMenu);
    CHECK(crt::MenuScreenOf("customize_clothing_screen") == crt::MenuScreen::kLeftMenu);
    CHECK(crt::MenuScreenOf("charactercreator_leave_screen") == crt::MenuScreen::kLeftMenu);
    CHECK(crt::MenuScreenOf("part_difficulty_screen") == crt::MenuScreen::kPartDifficulty);
    CHECK(crt::MenuScreenOf("splash_screen") == crt::MenuScreen::kTitle);
    CHECK(crt::MenuScreenOf("cal_welcome_screen") == crt::MenuScreen::kFit);
    CHECK(crt::MenuScreenOf("coop_endgame_screen") == crt::MenuScreen::kFit);
    CHECK(crt::MenuScreenOf("") == crt::MenuScreen::kFit);
}
