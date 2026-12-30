#include <doctest/doctest.h>
#include "src/Game/screen_list.h"

#include <vector>

using band3::ScreenListEntry;

namespace {

// UIManager::Poll's loop over a list of `count` at `begin`, which becomes
// `new_count` at `new_begin` while its entry `change_at` is polled: the
// addresses polled
std::vector<uint32_t> Walk(uint32_t begin, uint32_t count, uint32_t change_at, uint32_t new_begin,
                           uint32_t new_count) {
    std::vector<uint32_t> polled;
    uint32_t end = begin + count * 4;
    for (uint32_t at = begin; at != end && polled.size() < 10; at += 4) {
        polled.push_back(at);
        const uint32_t index = (at - begin) / 4;
        if (index == change_at) {
            begin = new_begin;
            end = new_begin + new_count * 4;
        }
        at = ScreenListEntry(begin, end, index);
    }
    return polled;
}

}  // namespace

TEST_CASE("an unchanged screen list is walked as it is") {
    CHECK(Walk(0x1000, 3, 99, 0, 0) == std::vector<uint32_t>{0x1000, 0x1004, 0x1008});
    CHECK(Walk(0x1000, 0, 99, 0, 0).empty());
}

TEST_CASE("a screen pushed during the walk is reached, wherever the list moved") {
    CHECK(Walk(0x1000, 1, 0, 0x2000, 2) == std::vector<uint32_t>{0x1000, 0x2004});
    CHECK(Walk(0x1000, 1, 0, 0x1000, 2) == std::vector<uint32_t>{0x1000, 0x1004});
    CHECK(Walk(0x2000, 2, 1, 0x1000, 3) == std::vector<uint32_t>{0x2000, 0x2004, 0x1008});
}

TEST_CASE("a list cut short during the walk ends it") {
    CHECK(Walk(0x1000, 3, 1, 0x1000, 1) == std::vector<uint32_t>{0x1000, 0x1004});
    CHECK(Walk(0x1000, 3, 0, 0x1000, 0) == std::vector<uint32_t>{0x1000});
    CHECK(Walk(0x1000, 2, 0, 0, 0) == std::vector<uint32_t>{0x1000});
}
