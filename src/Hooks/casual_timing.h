#pragma once

#include <cstdint>

// Casual timing (src/Hooks/casual_timing.cpp): hit windows that don't shrink
// below casual_timing_window on fast runs of notes. A song played with it saves
// no score.

namespace band3::casual_timing {

// A song is starting (GemPlayer::Start): forget whether the last one used it.
void OnSongStart();

// Around MetaPerformer::TriggerSongCompletion: when casual timing was on at any
// point in the song, marks it as cheating (as autoplay does) and the score as
// invalid, so the game saves and uploads no score and score history keeps no
// run; Game's invalid-score flag is put back afterwards.
class SongEndGuard {
public:
    SongEndGuard(uint8_t* base, uint32_t meta_performer);
    ~SongEndGuard();
    SongEndGuard(const SongEndGuard&) = delete;
    SongEndGuard& operator=(const SongEndGuard&) = delete;

private:
    uint8_t* base_;
    uint32_t game_ = 0;
    bool restore_ = false;
    uint8_t invalid_before_ = 0;
};

}  // namespace band3::casual_timing
