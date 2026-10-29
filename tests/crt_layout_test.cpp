// Checks src/Render/crt_layout.h, the CRT output's 4:3 relayout of a song:
// where each group of draws goes for one player, two and the vocals' strip
// alone, within the safe area of the 4:3 middle; a frame whose HUD doesn't
// split staying as it is; the clip-space move putting a draw's picture where
// the plan says, from the whole picture or a camera's viewport; and the
// tracks' rectangle held through a song.

#include <doctest/doctest.h>

#include <memory>
#include <vector>

#include "src/Render/crt_layout.h"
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

TEST_CASE("the tracks' rectangle grows at once and lets go after twice the hold") {
    crt::CrtLayoutHold hold;
    const PictureRect a{0.4f, 0.2f, 0.6f, 1.0f}, b{0.3f, 0.1f, 0.7f, 1.0f};
    CHECK(hold.Hold(a, 0).u0 == doctest::Approx(0.4));
    CHECK(hold.Hold(b, 1).u0 == doctest::Approx(0.3));
    // b still held well after it's gone
    CHECK(hold.Hold(a, vr::kHudHoldSeconds + 1).u0 == doctest::Approx(0.3));
    CHECK(hold.Hold(a, 2 * vr::kHudHoldSeconds + 2).u0 == doctest::Approx(0.4));
}
