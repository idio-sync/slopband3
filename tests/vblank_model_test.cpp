// Checks src/Render/vblank_model.h: which display native_phase_lock follows on
// band3's SDL_gpu present, when its next refresh is, and that the lock settles
// on that, where the paint's own time made it run away.

#include <doctest/doctest.h>

#include <algorithm>

#include "src/Hooks/frame_pacing.h"
#include "src/Render/vblank_model.h"

using namespace band3::render::vblank;

TEST_CASE("the only display lit is followed, whatever the window's says") {
    const std::vector<Scanout> deck{{3, 0, 800, 1280, 60.0}};
    // gamescope's own display, at the game's size
    CHECK(PickScanout(deck, {1280, 720, 59.96}) == 0);
    CHECK(PickScanout(deck, {}) == 0);
    CHECK_FALSE(PickScanout({}, {1920, 1080, 60}));
}

TEST_CASE("of several displays the window's is followed, by size and rate") {
    const std::vector<Scanout> two{{3, 0, 800, 1280, 60.0}, {3, 1, 1920, 1080, 60.0}};
    CHECK(PickScanout(two, {1920, 1080, 59.96}) == 1);
    // the Deck's panel is a portrait one, turned
    CHECK(PickScanout(two, {1280, 800, 60}) == 0);
    CHECK_FALSE(PickScanout(two, {1920, 1080, 75}));
    CHECK_FALSE(PickScanout(two, {1920, 1080, 0}));
    CHECK_FALSE(PickScanout(two, {}));
    // two alike can't be told apart
    CHECK_FALSE(PickScanout({{3, 0, 1920, 1080, 60.0}, {3, 1, 1920, 1080, 60.0}}, {1920, 1080, 60}));
    CHECK(PickScanout({{3, 0, 1920, 1080, 60.0}, {3, 1, 1920, 1080, 144.0}}, {1920, 1080, 144}) == 1);
}

TEST_CASE("the next refresh is the first after now") {
    CHECK(NextRefresh(1000, 100, 1000) == 1100);
    CHECK(NextRefresh(1000, 100, 1099) == 1100);
    CHECK(NextRefresh(1000, 100, 1100) == 1200);
    CHECK(NextRefresh(1000, 100, 5050) == 5100);
    // told from inside the blanking before it
    CHECK(NextRefresh(1000, 100, 990) == 1000);
    CHECK(NextRefresh(1000, 0, 5000) == 1000);
}

TEST_CASE("a frame published too late for a refresh goes by the one after") {
    // refreshes at 1000, 1100...: settled a quarter of a refresh before
    CHECK(NextTaken(1000, 100, 1010) == 1075);
    CHECK(NextTaken(1000, 100, 1074) == 1075);
    CHECK(NextTaken(1000, 100, 1075) == 1175);
    CHECK(NextTaken(1000, 100, 1099) == 1175);
}

namespace {

struct Settled {
    // the game's frames a second over the last ten seconds, and the median
    // time from a frame's publishing to its refresh's picture being settled
    double fps = 0;
    int64_t slack = 0;
};

// a minute of frames painted as they're published, 10 ms after their Present
// give or take 2, the lock told of the paint or of the display's next refresh
Settled Run(bool refreshes, int64_t phase) {
    using namespace band3::pacing;
    constexpr int64_t p = 16'666'667;
    constexpr uint64_t kFrames = 3600, kLast = 600;
    FrameCapSchedule cap;
    cap.SetPeriod(p);
    PhaseLock lock;
    int64_t pending = 0, now = 0, start = 0;
    std::vector<int64_t> slack;
    for (uint64_t frame = 1; frame <= kFrames; frame++) {
        const int64_t take = std::clamp(pending, -kNudgePerFrameNs, kNudgePerFrameNs);
        pending -= take;
        cap.Nudge(take);
        now = std::max(now, cap.Next(now));
        if (frame == kFrames - kLast) start = now;
        const int64_t published = now + 10'000'000 + int64_t(frame % 5) * 1'000'000 - 2'000'000;
        lock.Published(now, published);
        const int64_t shown = NextTaken(phase, p, published);
        pending += lock.Shown(frame, now, refreshes ? shown : published + 200'000, p);
        if (frame > kFrames - kLast) slack.push_back(shown - published);
    }
    std::nth_element(slack.begin(), slack.begin() + slack.size() / 2, slack.end());
    return {kLast / (double(now - start) / 1e9), slack[slack.size() / 2]};
}

}  // namespace

TEST_CASE("on a present that paints at once, the phase lock settles by the display's refreshes") {
    for (const int64_t phase : {0, 3'000'000, 6'000'000, 9'000'000, 12'000'000, 15'000'000}) {
        CAPTURE(phase);
        const Settled s = Run(true, phase);
        CHECK(s.fps == doctest::Approx(60.0).epsilon(0.0005));
        CHECK(s.slack > 7'000'000);
        CHECK(s.slack < 9'700'000);
        // by the paints it never settles: the game runs fast for ever
        CHECK(Run(false, phase).fps > 60.4);
    }
}
