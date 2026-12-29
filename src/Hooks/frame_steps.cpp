#include "src/Hooks/frame_steps.h"

#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include "generated/band3_init.h"

// The code that counts frames as 1/60 s each, put on frame_steps.h's clock.
// The hooks named in band3_midasm_hooks.toml's "Steps once a frame" sit in the
// middle of these functions; the others are here whole.

namespace {

// the game thread's
band3::frame_steps::Clock g_clock;

}  // namespace

namespace band3::frame_steps {

void RunFrame() {
    using Time = std::chrono::steady_clock;
    static std::optional<Time::time_point> last;
    const Time::time_point now = Time::now();
    if (last) g_clock.Advance(std::chrono::duration<double>(now - *last).count());
    last = now;
}

}  // namespace band3::frame_steps

// a step added once a frame
void FrameStepScaleHook(PPCRegister& step) {
    step.f64 = double(float(step.f64 * g_clock.Frames()));
}

// a counter about to go up by 1
void FrameStepCountHook(PPCRegister& counter) {
    counter.s64 += g_clock.Ticks() - 1;
}

// how far a filter goes to its target
void FrameStepShareHook(PPCRegister& share) {
    share.f64 = double(float(band3::frame_steps::ShareFor(share.f64, g_clock.Frames())));
}

// how much a filter keeps of what it had
void FrameStepKeepHook(PPCRegister& kept) {
    kept.f64 = double(float(std::pow(kept.f64, g_clock.Frames())));
}

// Tail::Poll's TaskMgr::DeltaSeconds: it adds one sample to a held note's wave
// for each 1 / tail_pulse_rate s in that, and at least one
void FrameStepTailHook(PPCRegister& delta_seconds) {
    if (delta_seconds.f64 > 0) delta_seconds.f64 = double(float(g_clock.Ticks() / 60.0));
}

// GemPlayer::FilteredWhammyBar takes the whammy as moving by its speed since
// the last poll. A bar has 256 positions, and going from one to the next in
// 1/240 s is already fast enough, so its speed is measured over 1/60 s.
void FrameStepWhammySpeedHook(PPCRegister& speed) {
    if (!g_clock.Ticks()) speed.f64 = 0;
}

// and where the bar was, with when, is kept until the next measurement
bool FrameStepWhammyKeepHook() { return !g_clock.Ticks(); }

// VibratoDetector::Analyze looks for a wave of 3 to 8 polls between peaks, and
// returns how many polls of singing it covers
extern "C" void __imp__VibratoDetector__Analyze(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(VibratoDetector__Analyze)
{
    if (!g_clock.Ticks()) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__VibratoDetector__Analyze(ctx, base);
    // Singer::Poll credits that many of its own polls, one a frame
    if (g_clock.Frames() > 0)
        ctx.r3.s64 = std::llround(ctx.r3.s32 / g_clock.Frames());
}

// Singer::UpdatePitchHistory averages the last 5 polls' pitches
extern "C" void __imp__Singer__UpdatePitchHistory(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(Singer__UpdatePitchHistory)
{
    if (g_clock.Ticks()) __imp__Singer__UpdatePitchHistory(ctx, base);
}

// NoteVoiceInst::Poll counts a note's length and its glide down in polls
extern "C" void __imp__NoteVoiceInst__Poll(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(NoteVoiceInst__Poll)
{
    if (g_clock.Ticks()) __imp__NoteVoiceInst__Poll(ctx, base);
}
