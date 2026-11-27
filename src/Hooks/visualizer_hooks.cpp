// The band's overdrive and broken streaks, for the music visualizer
// (src/Video/visualizer.h): each player's streak meter on their track
// (rb3-xenon bandtrack/StreakMeter.cpp) is told as its overdrive begins and
// ends, and as its streak breaks. The game's own work goes on as it was.

#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Video/visualizer.h"

extern "C" void __imp__StreakMeter__Overdrive(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(StreakMeter__Overdrive) {
    band3::visualizer::NoteOverdrive(ctx.r3.u32, true);
    __imp__StreakMeter__Overdrive(ctx, base);
}

extern "C" void __imp__StreakMeter__EndOverdrive(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(StreakMeter__EndOverdrive) {
    band3::visualizer::NoteOverdrive(ctx.r3.u32, false);
    __imp__StreakMeter__EndOverdrive(ctx, base);
}

extern "C" void __imp__StreakMeter__BreakStreak(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(StreakMeter__BreakStreak) {
    band3::visualizer::NoteStreakBroken();
    __imp__StreakMeter__BreakStreak(ctx, base);
}
