// Checks holding something until nobody is pressing anything
// (src/Hooks/quiet_wait.h).

#include <chrono>
#include <doctest/doctest.h>
#include "src/Hooks/quiet_wait.h"

using band3::QuietWait;
using namespace std::chrono_literals;

namespace {
const QuietWait::Clock::time_point kStart{1000s};
}

TEST_CASE("quiet wait: done at once when nobody is pressing anything") {
    QuietWait wait;
    CHECK(wait.Ask(kStart, {}));
    CHECK(wait.Ask(kStart, kStart - 1s));
}

TEST_CASE("quiet wait: waits for a second without a press") {
    QuietWait wait;
    CHECK_FALSE(wait.Ask(kStart, kStart - 100ms));
    CHECK_FALSE(wait.Due(kStart + 800ms, kStart - 100ms));
    // pressed again
    CHECK_FALSE(wait.Due(kStart + 1500ms, kStart + 700ms));
    CHECK(wait.Due(kStart + 1700ms, kStart + 700ms));
}

TEST_CASE("quiet wait: no longer than 30 seconds, from the first time it's asked for") {
    QuietWait wait;
    CHECK_FALSE(wait.Ask(kStart, kStart));
    CHECK_FALSE(wait.Ask(kStart + 20s, kStart + 20s));
    CHECK_FALSE(wait.Due(kStart + 29s, kStart + 29s));
    CHECK(wait.Due(kStart + 30s, kStart + 30s));
}

TEST_CASE("quiet wait: nothing waiting is never due") {
    QuietWait wait;
    CHECK_FALSE(wait.Due(kStart, {}));
    CHECK_FALSE(wait.Ask(kStart, kStart));
    wait.Clear();
    CHECK_FALSE(wait.Due(kStart + 60s, {}));
}
