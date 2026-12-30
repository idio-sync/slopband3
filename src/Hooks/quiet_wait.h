// something asked for, held until nobody is pressing anything
#pragma once
#include <chrono>
#include <optional>

namespace band3 {

// Something asked for waits until `kQuiet` has passed since the last press, but
// no longer than `kLongest` from when it was first asked for (someone going
// through a long list, or a controller with a button stuck).
class QuietWait {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds kQuiet{1};
    static constexpr std::chrono::seconds kLongest{30};

    // asked for: whether it can be done now, or else waits for Due
    bool Ask(Clock::time_point now, Clock::time_point last_press) {
        if (!asked_) asked_ = now;
        return Due(now, last_press);
    }

    // whether what waits can be done now; false with nothing waiting
    bool Due(Clock::time_point now, Clock::time_point last_press) const {
        return asked_ && (now - last_press >= kQuiet || now - *asked_ >= kLongest);
    }

    // done, or no longer wanted
    void Clear() { asked_.reset(); }

private:
    std::optional<Clock::time_point> asked_;
};

}  // namespace band3
