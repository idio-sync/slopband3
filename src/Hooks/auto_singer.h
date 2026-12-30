#pragma once
#include <cstdint>
#include <optional>

struct PPCContext;

// The game's singer without a controller (All Instruments Mode, the modifier
// mod_auto_vocals), added to the band for a party queue
// sign-up for vocals, so that nobody with an instrument is made to sing.

namespace band3::auto_singer {

// The party queue's song has vocals signed up for, at this difficulty
// (kNoDifficulty when it isn't said); none when it hasn't. Any thread.
void SetSignUp(std::optional<int> difficulty);

// game thread
void RunFrame(PPCContext& ctx, uint8_t* base);

}
