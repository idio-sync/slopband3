#pragma once

#include <cstdint>

// Harmonies fall back to lead vocals: a singer who picks Harmony for a song
// (or setlist) without harmonies sings its lead vocals instead of being told
// the part isn't available. src/Hooks/harmony_fallback.cpp.

struct PPCContext;

namespace band3::harmony_fallback {

// OvershellSlot::SelectPartImpl(TrackType, bool harmony, bool pro_drums), before
// the game's (head_to_head.cpp's override calls it): may turn a harmony pick
// into a lead vocals one. Keep the returned scope alive across the game's call.
class PickScope {
public:
    PickScope(PPCContext& ctx, uint8_t* base);
    ~PickScope();
    PickScope(const PickScope&) = delete;
    PickScope& operator=(const PickScope&) = delete;

private:
    bool active_ = false;
};

}  // namespace band3::harmony_fallback
