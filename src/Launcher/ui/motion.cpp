#include "motion.h"
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace band3::launcher::ui {

namespace {

// -1: the machine's setting; 0 or 1: the tests'
int g_forced = -1;
bool g_on = true;
double g_checked = -1e9;

int g_nudge_side = 0;
double g_nudge_at = -1e9;
// out at once, back over this long
constexpr double kNudgeTime = 0.14;
constexpr float kNudgeDistance = 3;

// fast at first, settling into place
float EaseOut(float t) {
    const float u = 1 - std::clamp(t, 0.0f, 1.0f);
    return 1 - u * u * u * u;
}

float Mix(float a, float b, float t) { return a + (b - a) * t; }

bool Near(const Rect& a, const Rect& b) {
    constexpr float kSlack = 0.5f;
    return std::abs(a.x0 - b.x0) < kSlack && std::abs(a.y0 - b.y0) < kSlack && std::abs(a.x1 - b.x1) < kSlack &&
           std::abs(a.y1 - b.y1) < kSlack;
}

}

bool MotionOn(double now) {
    if (g_forced >= 0) return g_forced == 1;
    if (now - g_checked >= 1.0 || now < g_checked) {
        g_checked = now;
#ifdef _WIN32
        BOOL on = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) g_on = on != FALSE;
#endif
    }
    return g_on;
}

void SetMotionForTests(bool on) { g_forced = on ? 1 : 0; }

void FollowSystemMotion() {
    g_forced = -1;
    g_checked = -1e9;
}

Rect Glide::At(double now) const {
    const float t = EaseOut(float((now - start_) / kTime));
    return {Mix(from_.x0, to_.x0, t), Mix(from_.y0, to_.y0, t), Mix(from_.x1, to_.x1, t), Mix(from_.y1, to_.y1, t)};
}

Rect Glide::Follow(Rect target, double now, float shift_y) {
    if (!placed_) {
        placed_ = true;
        from_ = to_ = target;
        last_move_ = -1;
    } else if (!Near(target, to_)) {
        const bool glide = MotionOn(now) && (last_move_ < 0 || now - last_move_ >= kRepeat);
        from_ = glide ? At(now) : target;
        to_ = target;
        start_ = now;
        last_move_ = now;
    }
    Rect r = At(now);
    r.y0 += shift_y;
    r.y1 += shift_y;
    return r;
}

float FadeIn(double since, double now) {
    if (!MotionOn(now)) return 1;
    return EaseOut(float((now - since) / kFadeTime));
}

void NudgeArrow(int direction, double now) {
    if (direction == 0 || !MotionOn(now)) return;
    g_nudge_side = direction < 0 ? -1 : 1;
    g_nudge_at = now;
}

float ArrowNudge(int side, double now) {
    if (side != g_nudge_side) return 0;
    const double t = (now - g_nudge_at) / kNudgeTime;
    if (t < 0 || t >= 1) return 0;
    const float u = float(1 - t);
    return kNudgeDistance * u * u;
}

}
