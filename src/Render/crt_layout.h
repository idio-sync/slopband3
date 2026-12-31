#pragma once

// The CRT output's relayout (crt_aspect relayout): a song's HUD and tracks
// rearranged to fit a 4:3 CRT. RB3 has no 4:3 layout of its own (on a 4:3 TV
// it draws its 16:9 picture letterboxed), so this is band3's. The venue is
// the middle 4:3 of the PC's picture (RB3 culls to its 16:9 view, so the
// middle is whole); the HUD's pieces (vr_hud.h: meter, score, top strip,
// rest) and the tracks (vr_pose.h's TrackCamerasOf) are drawn again over it,
// each group moved and scaled alike in both directions (gems and text keep
// their shape), within a title-safe share of the 4:3 picture
// (crt_safe_area), as a CRT cuts off its edges:
//   tracks: scaled down only if wider than the safe width, centred, their
//     bottom (RB3 runs it past the picture's) moved up to the safe area's
//   meter: kSideScale, its left edge at the safe area's
//   score: kSideScale, its right edge at the safe area's
//   top strip (lyrics, the vocals' strip, the title): scaled to the safe
//     width if wider, centred, its top within the safe area
//   rest: moved (not scaled) into the safe area
// then a meter or score that would overlap the top strip goes below it. A
// frame whose HUD doesn't split (a menu, the pause menu, a fade) or that has
// neither tracks nor a top strip isn't relaid: the CRT letterboxes it
// (crt_picture.h). The pieces are held through the song (vr::HudPieceHold), the
// tracks' rectangle with them (CrtLayoutHold), so nothing jitters.
//
// Each moved draw keeps its matrix, followed by a move in clip space, and is
// drawn in the whole picture rather than its camera's viewport (two players'
// tracks are drawn in 998-wide viewports), so nothing is cut at a viewport's
// edge (gpu_view.cpp's CRT view). No GPU here: unit-tested.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "src/Render/free_cam.h"
#include "src/Render/scene_capture.h"
#include "src/Render/soft_raster.h"
#include "src/Render/vr_hud.h"
#include "src/Render/vr_pose.h"

namespace band3::render::crt {

using vr::PictureRect;

// the meter's and score's scale
inline constexpr float kSideScale = 0.85f;
// between pieces moved apart
inline constexpr float kGap = 0.01f;
// the 4:3 middle of the 16:9 picture, in u
inline constexpr float kMiddleU0 = 0.125f, kMiddleU1 = 0.875f;

// A group's move in the picture's u v: u' = k u + du, v' = k v + dv
struct GroupMove {
    float k = 1, du = 0, dv = 0;
    bool Moved() const { return k != 1 || du != 0 || dv != 0; }
    PictureRect Of(const PictureRect& r) const {
        if (r.Empty()) return r;
        return {k * r.u0 + du, k * r.v0 + dv, k * r.u1 + du, k * r.v1 + dv};
    }
};
// scaled by k about (au, av), that point then put at (bu, bv)
inline GroupMove MoveAbout(float k, float au, float av, float bu, float bv) {
    return {k, bu - k * au, bv - k * av};
}

struct RelayoutPlan {
    bool ready = false;
    GroupMove tracks;
    GroupMove piece[vr::kHudPieces];
};

// the safe area of the 4:3 middle, `safe` (0..1) of it each way
inline PictureRect SafeArea(float safe) {
    safe = std::clamp(safe, 0.5f, 1.0f);
    const float mu = (kMiddleU1 - kMiddleU0) * (1 - safe) / 2, mv = (1 - safe) / 2;
    return {kMiddleU0 + mu, mv, kMiddleU1 - mu, 1 - mv};
}

inline bool Overlap(const PictureRect& a, const PictureRect& b) {
    return !a.Empty() && !b.Empty() && a.u0 < b.u1 && b.u0 < a.u1 && a.v0 < b.v1 && b.v0 < a.v1;
}

// The groups' moves for `tracks` (their drawn rectangle, held) and `p` (the
// HUD's pieces, held), within SafeArea(safe)
inline RelayoutPlan PlanRelayout(const PictureRect& tracks, const vr::HudPieces& p, float safe) {
    RelayoutPlan plan;
    const PictureRect& top = p.rect[int(vr::HudPiece::kTop)];
    if (!p.split || (tracks.Empty() && top.Empty())) return plan;
    plan.ready = true;
    const PictureRect s = SafeArea(safe);
    const float sw = s.u1 - s.u0;
    if (!tracks.Empty()) {
        const float k = std::min(1.0f, sw / (tracks.u1 - tracks.u0));
        const float mid = (tracks.u0 + tracks.u1) / 2;
        // the bottom (the player's name, the multiplier) up into the safe area
        plan.tracks = MoveAbout(k, mid, tracks.v1, 0.5f, std::min(tracks.v1, s.v1));
    }
    GroupMove& top_move = plan.piece[int(vr::HudPiece::kTop)];
    if (!top.Empty()) {
        const float k = std::min(1.0f, sw / (top.u1 - top.u0));
        const float mid = (top.u0 + top.u1) / 2;
        // centred unless it fits where it is
        const float half = k * (top.u1 - top.u0) / 2;
        const float at = mid - half >= s.u0 && mid + half <= s.u1 ? mid : 0.5f;
        top_move = MoveAbout(k, mid, top.v0, at, std::max(s.v0, top.v0));
    }
    const PictureRect top_now = top_move.Of(top);
    // a side piece below the top strip if it would overlap it, kept within
    // the safe area's height
    auto side = [&](vr::HudPiece kind, bool left) {
        const PictureRect& r = p.rect[int(kind)];
        if (r.Empty()) return;
        const float k = kSideScale, w = k * (r.u1 - r.u0), h = k * (r.v1 - r.v0);
        const float u0 = left ? s.u0 : s.u1 - w;
        float v0 = std::clamp(r.v1 - h, s.v0, s.v1 - h);
        PictureRect moved{u0, v0, u0 + w, v0 + h};
        if (Overlap(moved, top_now)) {
            v0 = std::min(top_now.v1 + kGap, s.v1 - h);
            moved = {u0, v0, u0 + w, v0 + h};
        }
        plan.piece[int(kind)] = MoveAbout(k, r.u0, r.v0, moved.u0, moved.v0);
    };
    side(vr::HudPiece::kMeter, true);
    side(vr::HudPiece::kScore, false);
    const PictureRect& rest = p.rect[int(vr::HudPiece::kRest)];
    if (!rest.Empty()) {
        auto into = [](float lo, float hi, float a, float b) {
            if (b - a > hi - lo) return (lo + hi) / 2 - (a + b) / 2;  // too big: centred
            return a < lo ? lo - a : b > hi ? hi - b : 0.0f;
        };
        plan.piece[int(vr::HudPiece::kRest)] = {1, into(s.u0, s.u1, rest.u0, rest.u1),
                                                into(s.v0, s.v1, rest.v0, rest.v1)};
    }
    return plan;
}

// RB3's board as every track camera sees it: its rails at x = +-kBoardHalfWidth
// on the plane z = 0, ending at y = kBoardFar (its near end, y -50, is below
// the picture)
inline constexpr float kBoardHalfWidth = 10.67f, kBoardFar = 270;

// point (x, y) of the board through camera `t`, as the picture's u v; false
// behind it
inline bool BoardPoint(const vr::TrackCamera& t, float x, float y, float& u, float& v) {
    const float p[3] = {x, y, 0};
    float c[4];
    freecam::Transform(p, t.view_proj, c);
    if (!(c[3] > 0)) return false;
    u = (t.viewport[0] + (c[0] / c[3] + 1) / 2 * t.viewport[2]) / float(t.target_w);
    v = (t.viewport[1] + (1 - c[1] / c[3]) / 2 * t.viewport[3]) / float(t.target_h);
    return true;
}

// The tracks' rectangle: a camera's rails from the board's far end to where
// they leave the bottom of its viewport. Taken from the cameras, not the
// frame's draws: those include sparks from hit gems, draws reaching past the
// near plane and the board's near end, all far wider than what's on screen and
// coming and going through a song, and a track scaled to them changes size.
// Rails seen as lines don't change as a camera flies along them. Two tracks or
// more take their viewports' width: scaled to their rails alone, the far end
// of two players' right track would reach under the score. A camera level with
// the board (its rails on the horizon, as a song's one at eye y -768) isn't a
// track's. One player's is in the picture's middle; Blitz's (blitz_road.cpp) is
// drawn once a part, to the sides too, by the one camera, whose place here may
// be any of theirs, so it's put there.
inline PictureRect TracksRect(const vr::TrackCams& tracks) {
    PictureRect out;
    float view_u0 = 1, view_u1 = 0;
    int boards = 0;
    for (int i = 0; i < tracks.count; i++) {
        const vr::TrackCamera& t = tracks.cams[i];
        if (!t.target_w || !t.target_h) continue;
        const float bottom = (t.viewport[1] + t.viewport[3]) / float(t.target_h);
        const float near_y = t.pose.eye[1] + 60, far_y = near_y + 240;
        auto rail = [&](float x, float& at) {
            float u0, v0, u1, v1;
            if (!BoardPoint(t, x, near_y, u0, v0) || !BoardPoint(t, x, far_y, u1, v1)) return false;
            if (!(v0 > v1 + 1e-3f)) return false;
            at = u0 + (u1 - u0) * (bottom - v0) / (v1 - v0);
            return true;
        };
        PictureRect r;
        r.v1 = bottom;
        float far_u;
        if (!rail(-kBoardHalfWidth, r.u0) || !rail(kBoardHalfWidth, r.u1) ||
            !BoardPoint(t, 0, kBoardFar, far_u, r.v0))
            continue;
        out = vr::Union(out, r);
        view_u0 = std::min(view_u0, t.viewport[0] / float(t.target_w));
        view_u1 = std::max(view_u1, (t.viewport[0] + t.viewport[2]) / float(t.target_w));
        boards++;
    }
    if (boards > 1) {
        out.u0 = view_u0;
        out.u1 = view_u1;
    } else if (tracks.count == 1 && !out.Empty()) {
        const float half = (out.u1 - out.u0) / 2;
        out.u0 = 0.5f - half;
        out.u1 = 0.5f + half;
    }
    return out;
}

// The options the HUD's pieces are found with: the HUD from post_boundary, the
// tracks' draws not the HUD's
inline RasterOptions HudOptionsFor(const FrameCapture& fc, const vr::TrackCams& tracks) {
    RasterOptions o;
    o.part = BackBufferPart::kHud;
    o.hud_from = fc.post_boundary;
    for (int i = 0; i < tracks.count && i < RasterOptions::kEyeCams; i++)
        o.eye_cams[i] = tracks.cams[i].cam;
    return o;
}

// clip x' = sx x + tx w, y' = sy y + ty w: `m` (k, du, dv in the picture) for
// a draw in viewport (vx, vy, vw, vh) of a tw x th back buffer, drawn in the
// whole picture
inline Mat4 ClipMove(const GroupMove& m, float vx, float vy, float vw, float vh, float tw,
                     float th) {
    const float nx = vx / tw, nw = vw / tw, ny = vy / th, nh = vh / th;
    Mat4 out{};
    for (int i = 0; i < 4; i++) out.m[i][i] = 1;
    out.m[0][0] = m.k * nw;
    out.m[3][0] = m.k * nw + 2 * (m.k * nx + m.du) - 1;
    out.m[1][1] = m.k * nh;
    out.m[3][1] = 1 - m.k * nh - 2 * (m.k * ny + m.dv);
    return out;
}

// Per draw of `fc`: its matrix in the CRT's relaid picture (`vp`), and
// whether it's drawn in the whole picture (`whole`, the moved ones); the
// unmoved keep theirs. `o` is HudOptionsFor's. DrawRect quads stay (their
// rect isn't moved), as do draws over the whole picture.
inline void ApplyRelayout(const FrameCapture& fc, const RasterOptions& o, const RelayoutPlan& plan,
                          std::vector<Mat4>& vp, std::vector<uint8_t>& whole) {
    vp.resize(fc.draws.size());
    whole.assign(fc.draws.size(), 0);
    for (size_t d = 0; d < fc.draws.size(); d++) vp[d] = fc.draws[d].view_proj;
    if (!plan.ready) return;
    const uint32_t from = HudFrom(o, fc);
    if (from == 0 || from == FrameCapture::kNoPost) return;
    for (size_t d = from; d < fc.draws.size(); d++) {
        const DrawItem& it = fc.draws[d];
        if (!DrawnToBackBuffer(it) || it.rect_shader >= 0) continue;
        const GroupMove* move = nullptr;
        if (OnEyeCam(o, it)) {
            move = &plan.tracks;
        } else {
            if (it.draw_mode != kDrawModeNormal) continue;
            PictureRect r;
            if (!vr::HudDrawRect(fc, it, r)) continue;
            if (r.u1 - r.u0 >= vr::kHudFull && r.v1 - r.v0 >= vr::kHudFull) continue;
            move = &plan.piece[int(vr::HudPieceOf(r))];
        }
        if (!move->Moved()) continue;
        // the draw's camera's viewport, as vr::ShiftHudPieces reads it
        float tw = 1280, th = 720, v[4] = {0, 0, 1280, 720};
        const CameraView* view = it.cam ? CameraOf(fc, it.cam) : nullptr;
        if (!view && !fc.cameras.empty()) view = &fc.cameras[0];
        if (view && view->target_w && view->target_h) {
            tw = v[2] = float(view->target_w);
            th = v[3] = float(view->target_h);
            if (it.cam && view->cam == it.cam && view->viewport[2] > 0 && view->viewport[3] > 0)
                for (int k = 0; k < 4; k++) v[k] = view->viewport[k];
        }
        vp[d] = freecam::Mul(it.view_proj, ClipMove(*move, v[0], v[1], v[2], v[3], tw, th));
        whole[d] = 1;
    }
}

// The tracks' rectangle held through a song beside vr::HudPieceHold's pieces:
// its union over the last kHudHoldSeconds to twice that, so a camera missing
// from a frame doesn't move it, and it lets go once a track leaves
class CrtLayoutHold {
 public:
    // `t` in seconds of a steady clock
    PictureRect Hold(const PictureRect& now, double t) {
        if (from_ < 0) from_ = t;
        if (t - from_ >= vr::kHudHoldSeconds) {
            bucket_[0] = bucket_[1];
            bucket_[1] = {};
            from_ = t;
        }
        bucket_[1] = vr::Union(bucket_[1], now);
        return vr::Union(bucket_[0], bucket_[1]);
    }
    void Reset() { *this = CrtLayoutHold(); }

 private:
    PictureRect bucket_[2];
    double from_ = -1;
};

}  // namespace band3::render::crt
