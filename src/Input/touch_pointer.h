#pragma once
#include <cstdint>
#include <optional>
#include <vector>
#include "touch_play.h"

// A finger as the mouse, for band3's launcher and dialogs and the game's menus,
// which all take a mouse (touch_controls). SDL's own conversion presses the
// button as the finger lands, so a list couldn't be dragged without choosing
// the row the drag began on. Here a tap clicks as the finger lifts, a drag up
// or down turns the wheel, and one that starts sideways holds the button and
// moves (a slider). Kept apart from SDL so it can be unit tested.

namespace band3::input::touch {

struct PointerEvent {
    enum class Kind { kMove, kPress, kRelease, kWheel };
    Kind kind = Kind::kMove;
    Point at;
    // notches, up (toward the top of a list) positive
    float wheel = 0;

    bool operator==(const PointerEvent&) const = default;
};

class TouchPointer {
public:
    // in frame pixels: how far a finger moves before it's a drag, and how far
    // a drag goes for each notch of the wheel
    static constexpr float kSlop = 16.0f;
    static constexpr float kPerNotch = 44.0f;

    // Only the first finger down is the mouse. `scale`: FrameIn's.
    std::vector<PointerEvent> Down(uint64_t finger, Point at, float scale);
    std::vector<PointerEvent> Move(uint64_t finger, Point at);
    std::vector<PointerEvent> Up(uint64_t finger, Point at);
    // the finger is no longer the mouse's (a song started): a button held is
    // let go
    std::vector<PointerEvent> Cancel();

private:
    enum class Doing { kWaiting, kScrolling, kDragging };
    std::optional<uint64_t> finger_;
    Doing doing_ = Doing::kWaiting;
    Point start_, last_;
    float scale_ = 1;
    // dragged since the last notch
    float scrolled_ = 0;
};

}
