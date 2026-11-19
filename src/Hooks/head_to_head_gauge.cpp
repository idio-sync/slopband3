#include "src/Hooks/head_to_head_gauge.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include "src/Hooks/aspect_model.h"

// Head to Head's gauge, apart from ImGui and the game (head_to_head_gauge.h).

namespace band3::head_to_head::gauge {

namespace {

constexpr double kPi = 3.14159265358979323846;

// A CSS cubic-bezier timing function (0,0), (x1,y1), (x2,y2), (1,1) at
// progress x: the curve's t for that x (Newton's method, bisection when it
// stalls), then its y there
double CubicBezier(double x1, double y1, double x2, double y2, double x) {
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    auto bx = [&](double t) { return 3 * (1 - t) * (1 - t) * t * x1 + 3 * (1 - t) * t * t * x2 + t * t * t; };
    auto by = [&](double t) { return 3 * (1 - t) * (1 - t) * t * y1 + 3 * (1 - t) * t * t * y2 + t * t * t; };
    auto dx = [&](double t) {
        return 3 * (1 - t) * (1 - t) * x1 + 6 * (1 - t) * t * (x2 - x1) + 3 * t * t * (1 - x2);
    };
    double t = x;
    for (int i = 0; i < 8; i++) {
        const double err = bx(t) - x;
        if (std::fabs(err) < 1e-7) return by(t);
        const double d = dx(t);
        if (std::fabs(d) < 1e-6) break;
        t -= err / d;
    }
    double lo = 0, hi = 1;
    t = x;
    for (int i = 0; i < 60; i++) {
        const double v = bx(t);
        if (std::fabs(v - x) < 1e-7) break;
        if (v < x) lo = t; else hi = t;
        t = (lo + hi) / 2;
    }
    return by(t);
}

// CSS's ease-out, the flash's
double EaseOut(double x) { return CubicBezier(0, 0, 0.58, 1, x); }

}  // namespace

const char* ModeName(Mode mode) {
    switch (mode) {
    case Mode::kDuel: return "score_duel";
    case Mode::kTug: return "tug_of_war";
    case Mode::kNone: break;
    }
    return "none";
}

double Tenths(double accuracy) { return std::round(accuracy * 10.0) / 10.0; }

namespace {

// the left's lead over the right in points, as the readouts show them; 0 when
// level to the tenth or either has no notes judged yet
double DuelLead(const Side& left, const Side& right) {
    if (left.notes <= 0 || right.notes <= 0) return 0;
    const double lead = Tenths(left.accuracy) - Tenths(right.accuracy);
    return std::fabs(lead) < 0.05 ? 0 : lead;
}

}  // namespace

double DuelLean(const Side& left, const Side& right) {
    return std::clamp(-DuelLead(left, right) / kDuelFullLead, -1.0, 1.0);
}

int Leader(double lean) {
    if (std::fabs(lean) < kCentre) return -1;
    return lean < 0 ? kLeft : kRight;
}

std::string Upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

std::string TitleText(Mode mode) {
    switch (mode) {
    case Mode::kDuel: return "SCORE DUEL";
    case Mode::kTug: return "TUG OF WAR";
    case Mode::kNone: break;
    }
    return "";
}

std::string SubText(const Snapshot& s) {
    if (s.mode == Mode::kTug) {
        if (s.turns <= 0) return "";
        return "TURN " + std::to_string(std::clamp(s.turn, 1, s.turns)) + " / " +
               std::to_string(s.turns);
    }
    if (s.mode != Mode::kDuel) return "";
    const double lead = DuelLead(s.sides[kLeft], s.sides[kRight]);
    if (lead == 0) return "EVEN";
    char points[32];
    std::snprintf(points, sizeof points, " +%.1f%%", std::fabs(lead));
    return Upper(s.sides[lead > 0 ? kLeft : kRight].name) + points;
}

void Finish(Snapshot& s) {
    if (s.mode == Mode::kDuel) s.lean = DuelLean(s.sides[kLeft], s.sides[kRight]);
    s.lean = std::clamp(s.lean, -1.0, 1.0);
    const int leader = Leader(s.lean);
    s.sides[kLeft].leads = leader == kLeft;
    s.sides[kRight].leads = leader == kRight;
    s.sides[kLeft].playing = s.playing == kLeft;
    s.sides[kRight].playing = s.playing == kRight;
    s.title = TitleText(s.mode);
    s.sub = SubText(s);
}

void Feed::Set(const Snapshot& s) {
    std::lock_guard lock(mutex_);
    snapshot_ = s;
}

Snapshot Feed::Get() const {
    std::lock_guard lock(mutex_);
    return snapshot_;
}

Feed& TheFeed() {
    static Feed feed;
    return feed;
}

namespace {
std::atomic<bool> g_lettering_wanted{false};
}

void WantLettering() { g_lettering_wanted.store(true, std::memory_order_relaxed); }

bool LetteringWanted() { return g_lettering_wanted.load(std::memory_order_relaxed); }

// The layout ---------------------------------------------------------------------

Layout GaugeLayout() {
    constexpr float u = kUnit;
    Layout l;
    // the mockup's .gauge: 21 wide, its content 0.9 in from each side
    const float half = 21.0f / 2 * u;
    const float inner = half - 0.9f * u;
    const float row_gap = 0.38f * u;
    // the tube, centred on the rope's centre
    const float tube_half_h = 1.45f / 2 * u;
    l.tube = {-inner, -tube_half_h, inner, tube_half_h};
    l.tube_radius = std::min(0.75f * u, tube_half_h);
    l.bezel = 0.2f * u;
    l.glass = {l.tube.x0 + l.bezel, l.tube.y0 + l.bezel, l.tube.x1 - l.bezel, l.tube.y1 - l.bezel};
    l.glass_radius = std::min(0.6f * u, l.glass.H() / 2);
    const float step_from = l.glass.x0 + 0.6f * u, step_to = l.glass.x1 - 0.6f * u;
    for (int i = 0; i < kSteps; i++) {
        l.steps[size_t(i)] = step_from + (step_to - step_from) * float(i) / float(kSteps - 1);
    }
    l.notch = {-0.11f * u, l.tube.y0 - 0.38f * u, 0.11f * u, l.tube.y1 + 0.38f * u};
    l.needle_d = 2.1f * u;
    l.ring = 0.24f * u;
    l.rim = 0.07f * u;
    l.travel = 0.45f * l.tube.W();
    // the head line above, its row a line of the title's size (0.95) tall
    l.title_px = 0.95f * u;
    l.sub_px = 0.78f * u;
    const float head_h = 1.15f * u;
    l.head = {-inner + 0.3f * u, l.tube.y0 - row_gap - head_h, inner - 0.3f * u, l.tube.y0 - row_gap};
    // the ends below, a line of the names' size (0.8) tall
    l.name_px = 0.8f * u;
    l.playing_px = 0.62f * u;
    l.gem_w = 1.5f * u;
    l.gem_h = 0.72f * u;
    l.gem_radius = 0.22f * u;
    l.gem_rim = 0.1f * u;
    l.gap = 0.45f * u;
    const float ends_h = 0.96f * u;
    l.ends = {-inner + 0.1f * u, l.tube.y1 + row_gap, inner - 0.1f * u, l.tube.y1 + row_gap + ends_h};
    l.gauge = {-half, l.head.y0, half, l.ends.y1};
    // the flash: the tube's width, 0.6 above and below it; an ellipse 9% by
    // 60% of that growing to 30% by 90%
    l.flash_h = l.tube.H() + 1.2f * u;
    l.flash_r0[0] = 0.09f * l.tube.W();
    l.flash_r0[1] = 0.6f * l.flash_h;
    l.flash_r1[0] = 0.30f * l.tube.W();
    l.flash_r1[1] = 0.9f * l.flash_h;
    return l;
}

float NeedleX(const Layout& l, double lean) {
    return l.tube.Cx() + float(std::clamp(lean, -1.0, 1.0)) * l.travel;
}

Rect FillRect(const Layout& l, double lean) {
    const float x = std::clamp(NeedleX(l, lean), l.glass.x0, l.glass.x1);
    const float c = l.glass.Cx();
    return {std::min(x, c), l.glass.y0, std::max(x, c), l.glass.y1};
}

Rect EndGem(const Layout& l, int side) {
    const float y0 = l.ends.Cy() - l.gem_h / 2;
    if (side == kLeft) return {l.ends.x0, y0, l.ends.x0 + l.gem_w, y0 + l.gem_h};
    return {l.ends.x1 - l.gem_w, y0, l.ends.x1, y0 + l.gem_h};
}

float NameRoom(const Layout& l) { return l.ends.W() - kEndsGap - 2 * (l.gem_w + l.gap); }

float NameScale(const Layout& l, float left_w, float right_w) {
    const float both = left_w + right_w;
    const float room = NameRoom(l);
    if (both <= room || both <= 0) return 1.0f;
    return std::max(kMinNameScale, room / both);
}

Rect ReadoutGem(const Rect& readout, int side, float scale) {
    static const Layout l = GaugeLayout();
    const float w = 0.9f * l.gem_w * scale, h = 0.9f * l.gem_h * scale, gap = l.gap * scale;
    const float y0 = readout.Cy() - h / 2;
    if (side == kLeft) return {readout.x0 - gap - w, y0, readout.x0 - gap, y0 + h};
    return {readout.x1 + gap, y0, readout.x1 + gap + w, y0 + h};
}

// Where it all goes in the window ---------------------------------------------

Picture PictureInWindow(uint32_t window_w, uint32_t window_h, bool fill, bool letterbox) {
    const float w = float(window_w), h = float(window_h);
    if (!window_w || !window_h) return {};
    if (fill) {
        if (aspect::RelaidWindow(window_w, window_h, true)) {
            // the middle of a 16:9 picture as tall as the window
            const float pw = h * 16.0f / 9.0f;
            return {(w - pw) / 2, 0, pw, h};
        }
        return {0, 0, w, h};
    }
    if (!letterbox) return {0, 0, w, h};
    if (w * 9.0f > h * 16.0f) {
        const float pw = h * 16.0f / 9.0f;
        return {(w - pw) / 2, 0, pw, h};
    }
    const float ph = w * 9.0f / 16.0f;
    return {0, (h - ph) / 2, w, ph};
}

Point ToWindow(const Picture& picture, const Move& move, const Uv& at) {
    const float u = move.k * at.u + move.du, v = move.k * at.v + move.dv;
    return {picture.x + u * picture.w, picture.y + v * picture.h};
}

float FrameScale(const Picture& picture, const Move& move) {
    return move.k * std::min(picture.w / kFrameWidth, picture.h / kFrameHeight);
}

// The motion ------------------------------------------------------------------

double Overshoot(double x) { return CubicBezier(0.34, 1.35, 0.64, 1.0, x); }

double Motion::At(double now) const {
    const double p = std::clamp((now - start_) / kGlide, 0.0, 1.0);
    return from_ + (to_ - from_) * Overshoot(p);
}

Drawn Motion::Update(const Snapshot& s, double now, bool motion, const Layout& layout) {
    const double target = std::clamp(s.lean, -1.0, 1.0);
    if (!placed_ || s.song != song_) {
        // a new song, or the same started over: the needle where it belongs
        placed_ = true;
        song_ = s.song;
        from_ = to_ = target;
        start_ = -1e9;
        turns_over_ = s.turns_over;
        lean_at_turn_ = target;
        flash_start_ = -1e9;
    }
    if (std::fabs(target - to_) > 1e-9) {
        // from wherever it is now, gliding or not
        from_ = motion ? At(now) : target;
        to_ = target;
        start_ = now;
    }
    if (!motion) from_ = to_;
    if (s.turns_over != turns_over_) {
        // a turn's end that moved the meter flashes at its new place
        if (s.turns_over > turns_over_ && std::fabs(target - lean_at_turn_) > 1e-9 && motion) {
            flash_start_ = now;
            flash_lean_ = target;
        }
        turns_over_ = s.turns_over;
        lean_at_turn_ = target;
    }

    Drawn d;
    d.lean = std::clamp(At(now), -1.0, 1.0);
    const double since = now - flash_start_;
    if (motion && since >= 0 && since < kFlash) {
        const double e = EaseOut(since / kFlash);
        d.flash = true;
        d.flash_lean = flash_lean_;
        d.flash_t = float(since / kFlash);
        d.flash_rx = float(layout.flash_r0[0] + (layout.flash_r1[0] - layout.flash_r0[0]) * e);
        d.flash_ry = float(layout.flash_r0[1] + (layout.flash_r1[1] - layout.flash_r0[1]) * e);
        d.flash_alpha = float(1.0 - e);
    }
    if (s.playing == kLeft || s.playing == kRight) {
        if (motion) {
            d.glow = float((1.0 - std::cos(2.0 * kPi * std::fmod(now, kPulse) / kPulse)) / 2.0);
            d.playing_alpha = 1.0f - 0.6f * d.glow;
        } else {
            d.glow = 1.0f;
            d.playing_alpha = 1.0f;
        }
    }
    return d;
}

}  // namespace band3::head_to_head::gauge
