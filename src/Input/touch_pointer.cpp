#include "touch_pointer.h"
#include <algorithm>
#include <cmath>

namespace band3::input::touch {

using Kind = PointerEvent::Kind;

std::vector<PointerEvent> TouchPointer::Down(uint64_t finger, Point at, float scale) {
    if (finger_) return {};
    finger_ = finger;
    doing_ = Doing::kWaiting;
    start_ = last_ = at;
    scale_ = scale > 0 ? scale : 1;
    scrolled_ = 0;
    // highlights what's under it
    return {{.kind = Kind::kMove, .at = at}};
}

std::vector<PointerEvent> TouchPointer::Move(uint64_t finger, Point at) {
    if (finger_ != finger) return {};
    std::vector<PointerEvent> out;
    if (doing_ == Doing::kWaiting) {
        const float dx = std::abs(at.x - start_.x), dy = std::abs(at.y - start_.y);
        if (std::max(dx, dy) < kSlop * scale_) return {};
        doing_ = dy >= dx ? Doing::kScrolling : Doing::kDragging;
        if (doing_ == Doing::kDragging) out.push_back({.kind = Kind::kPress, .at = start_});
    }
    if (doing_ == Doing::kDragging) {
        out.push_back({.kind = Kind::kMove, .at = at});
    } else {
        // the list goes with the finger: down shows what's above. The pointer
        // stays where the drag began, over the list.
        scrolled_ += (at.y - last_.y) / (kPerNotch * scale_);
        const float notches = std::trunc(scrolled_);
        if (notches != 0) {
            scrolled_ -= notches;
            out.push_back({.kind = Kind::kWheel, .at = start_, .wheel = notches});
        }
    }
    last_ = at;
    return out;
}

std::vector<PointerEvent> TouchPointer::Up(uint64_t finger, Point at) {
    if (finger_ != finger) return {};
    finger_.reset();
    switch (doing_) {
    case Doing::kWaiting:
        return {{.kind = Kind::kMove, .at = start_},
                {.kind = Kind::kPress, .at = start_},
                {.kind = Kind::kRelease, .at = start_}};
    case Doing::kDragging: return {{.kind = Kind::kRelease, .at = at}};
    case Doing::kScrolling: break;
    }
    return {};
}

std::vector<PointerEvent> TouchPointer::Cancel() {
    if (!finger_) return {};
    finger_.reset();
    if (doing_ != Doing::kDragging) return {};
    return {{.kind = Kind::kRelease, .at = last_}};
}

}
