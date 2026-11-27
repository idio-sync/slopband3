#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// Character physics on the console's clock (char_physics.cpp). RB3 steps its
// hair and cloth (CharHair, CharSleeve) once per poll, each step sized for the
// venue's rate: 30 steps a second of 1/30 s on the console, where a 30 fps
// venue is polled every other 60 Hz frame. band3 polls the venue up to every
// frame, so these run each object on its own accumulator of unpaused game time
// at the console's step rate, and draw the pose between the last two steps.
// The per-poll smoothing filters (CharLookAt's source filter, CharIKHead's
// head filter) blend a fixed share per poll; they get the share that many
// console polls would have blended.

namespace band3::char_physics {

// The console's steps a second for a CharHair or CharSleeve: 30 while a
// post-processing rate is set (the venues', and the characters' that follow
// it, whatever background_fps or Deluxe's Venue FPS ask for), else 60 (no
// post-processing: the console stepped every 60 Hz frame).
inline double ConsoleStepRate(bool has_post) { return has_post ? 30.0 : 60.0; }

// The console's polls a second for a per-poll filter: a world with a
// post-processing rate polled at 30, anything else every 60 Hz frame.
inline double ConsolePollRate(bool in_world, bool has_post) {
    return in_world && has_post ? 30.0 : 60.0;
}

// The share of the way to its target a filter that blends `share` per console
// poll (`rate` a second) moves in `dt` seconds. dt < 0 (not known: the first
// poll) gives one poll's share.
inline double TimeBasedShare(double share, double dt, double rate) {
    if (dt < 0 || !(rate > 0)) return share;
    if (share >= 1) return dt > 0 ? 1.0 : 0.0;
    return 1.0 - std::pow(1.0 - share, dt * rate);
}

// One object's step clock.
struct StepClock {
    double acc = 0;      // seconds since the last step
    bool started = false;
};

// What a poll does: `steps` steps now (each one console step), then draws the
// pose `alpha` of the way from the step before the last to the last (1: the
// last step's pose as it is).
struct StepPlan {
    int steps = 0;
    double alpha = 1;
};

inline constexpr int kMaxStepsPerPoll = 3;

// A poll `dt` seconds of unpaused game time after the last, for a clock that
// steps every `period` seconds. `drawn_every` is how far apart in time the
// polls whose pose is drawn are (the world's frame period; a poll's own
// interval where every poll is drawn), and `drawn_now` says this poll's pose
// is drawn. The first poll steps once, as the game does.
//
// The drawn pose lags the last step by `period - drawn_every` at most, so it
// moves evenly from one drawn frame to the next; drawn no more often than it
// steps (the venue at its own rate), it's the last step's, as on the console.
// Where steps are a whole number of drawn frames apart, the clock lines its
// steps up with the drawn polls (moving them by under half a drawn frame,
// once), so each drawn frame moves the same share of a step.
// A hitch steps kMaxStepsPerPoll at most and drops the rest.
inline StepPlan Advance(StepClock& clock, double dt, double period, double drawn_every,
                        bool drawn_now) {
    StepPlan plan;
    if (!(period > 0)) return plan;
    if (!clock.started) {
        clock.started = true;
        clock.acc = 0;
        plan.steps = 1;
        return plan;
    }
    if (dt > 0) clock.acc += dt;
    constexpr double kEps = 1e-6;
    if (drawn_now && drawn_every > 0 && drawn_every < period * (1 - kEps)) {
        const double ratio = period / drawn_every;
        if (std::abs(ratio - std::round(ratio)) < 0.01)
            clock.acc = std::round(clock.acc / drawn_every) * drawn_every;
    }
    const double due = std::floor(clock.acc / period + kEps);
    if (due > 0) {
        clock.acc = std::max(0.0, clock.acc - due * period);
        plan.steps = static_cast<int>(std::min<double>(due, kMaxStepsPerPoll));
    }
    const double lead = drawn_every > 0 ? drawn_every : 0;
    plan.alpha = std::clamp((clock.acc + lead) / period, 0.0, 1.0);
    if (plan.alpha > 1 - kEps) plan.alpha = 1;
    return plan;
}

// Row-vector transforms as RB3 keeps them: a point p in a frame is
// p.x * m[0] + p.y * m[1] + p.z * m[2] + v in its parent.
struct Vec3 {
    double x = 0, y = 0, z = 0;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 Lerp(Vec3 a, Vec3 b, double t) { return a + (b - a) * t; }
inline Vec3 Normalized(Vec3 a) {
    const double len = std::sqrt(Dot(a, a));
    return len > 0 ? a * (1 / len) : a;
}

struct Xfm {
    Vec3 m[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 v;
};

// a direction in `f`'s frame, to its parent's
inline Vec3 DirFromLocal(const Xfm& f, Vec3 d) { return f.m[0] * d.x + f.m[1] * d.y + f.m[2] * d.z; }
inline Vec3 FromLocal(const Xfm& f, Vec3 p) { return DirFromLocal(f, p) + f.v; }

// the other way: solves d = l.x m0 + l.y m1 + l.z m2 (any invertible m, scaled
// or not); a degenerate frame gives zero
inline Vec3 DirToLocal(const Xfm& f, Vec3 d) {
    const Vec3 c0 = Cross(f.m[1], f.m[2]);
    const double det = Dot(f.m[0], c0);
    if (std::abs(det) < 1e-12) return {};
    const Vec3 c1 = Cross(f.m[2], f.m[0]);
    const Vec3 c2 = Cross(f.m[0], f.m[1]);
    return Vec3{Dot(d, c0), Dot(d, c1), Dot(d, c2)} * (1 / det);
}
inline Vec3 ToLocal(const Xfm& f, Vec3 p) { return DirToLocal(f, p - f.v); }

// `world` in `parent`'s frame, and back
inline Xfm XfmToLocal(const Xfm& parent, const Xfm& world) {
    Xfm local;
    for (int i = 0; i < 3; i++) local.m[i] = DirToLocal(parent, world.m[i]);
    local.v = ToLocal(parent, world.v);
    return local;
}
inline Xfm XfmFromLocal(const Xfm& parent, const Xfm& local) {
    Xfm world;
    for (int i = 0; i < 3; i++) world.m[i] = DirFromLocal(parent, local.m[i]);
    world.v = FromLocal(parent, local.v);
    return world;
}

// Between two rigid frames: positions lerped, axes lerped and made orthonormal
// again the way CharSleeve builds its bone (z first, y across it, x = y × z),
// keeping the lengths the axes had.
inline Xfm LerpXfm(const Xfm& a, const Xfm& b, double t) {
    Xfm out;
    out.v = Lerp(a.v, b.v, t);
    const Vec3 z = Lerp(a.m[2], b.m[2], t);
    const Vec3 y = Lerp(a.m[1], b.m[1], t);
    double len[3];
    for (int i = 0; i < 3; i++)
        len[i] = std::sqrt(Dot(a.m[i], a.m[i])) * (1 - t) + std::sqrt(Dot(b.m[i], b.m[i])) * t;
    const Vec3 zn = Normalized(z);
    const Vec3 yn = Normalized(y - zn * Dot(y, zn));
    const Vec3 xn = Cross(yn, zn);
    out.m[0] = xn * len[0];
    out.m[1] = yn * len[1];
    out.m[2] = zn * len[2];
    return out;
}

}  // namespace band3::char_physics
