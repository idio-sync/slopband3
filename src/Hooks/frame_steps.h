#pragma once

#include <algorithm>
#include <cmath>

// RB3 steps some of its effects and filters once a frame, as if every frame
// were 1/60 s, so they run faster the higher the frame rate. This turns the
// real time between frames into the 60 Hz frames the console would have had.

namespace band3::frame_steps {

class Clock {
public:
    // a stall counts as this many frames at most
    static constexpr double kMaxFrames = 4.0;

    // a frame began, `seconds` after the last one
    void Advance(double seconds) {
        frames_ = std::clamp(seconds * 60.0, 0.0, kMaxFrames);
        owed_ += frames_;
        // to the nearest, so that a 60 fps game's uneven frames each get one
        ticks_ = static_cast<int>(std::lround(owed_));
        owed_ -= ticks_;
    }

    // how many 60 Hz frames long this frame is (0.25 at 240 fps)
    double Frames() const { return frames_; }
    // how many 60 Hz frames begin in this frame (1 in every fourth at 240 fps)
    int Ticks() const { return ticks_; }

private:
    double frames_ = 1.0;
    int ticks_ = 1;
    double owed_ = 0.0;
};

// `share`, how far a filter goes to its target in a 60 Hz frame, for one
// `frames` of those long
inline double ShareFor(double share, double frames) {
    return 1.0 - std::pow(1.0 - share, frames);
}

// App::DrawRegular calls this once a frame (frame_counter.cpp)
void RunFrame();

}  // namespace band3::frame_steps
