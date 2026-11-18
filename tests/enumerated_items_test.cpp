// Checks the items band3 serves for a content enumerator it took over
// (src/Content/enumerated_items.h), as v0.11's StaticItemList::Write hands them out.

#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "src/Content/enumerated_items.h"

using band3::content::EnumeratedItems;

TEST_CASE("enumerated items come out a call's worth at a time, then no more files") {
    EnumeratedItems items(4, 2);
    for (uint8_t i = 1; i <= 3; i++) {
        const std::array<uint8_t, 4> item{i, i, i, i};
        items.Append(item.data());
    }
    CHECK(items.count() == 3);

    std::array<uint8_t, 8> out{};
    uint32_t written = 99;
    CHECK(items.Take(out.data(), &written) == 0);
    CHECK(written == 2);
    CHECK(out == std::array<uint8_t, 8>{1, 1, 1, 1, 2, 2, 2, 2});

    out.fill(0);
    CHECK(items.Take(out.data(), &written) == 0);
    CHECK(written == 1);
    CHECK(out == std::array<uint8_t, 8>{3, 3, 3, 3, 0, 0, 0, 0});

    written = 99;
    CHECK(items.Take(out.data(), &written) == EnumeratedItems::kNoMoreFiles);
    CHECK(written == 99);
}

TEST_CASE("an enumerator with nothing in it says no more files at once") {
    EnumeratedItems items(0x148, 1);
    uint32_t written = 0;
    std::array<uint8_t, 0x148> out{};
    CHECK(items.Take(out.data(), &written) == EnumeratedItems::kNoMoreFiles);
    // 0 items a call is taken as 1
    EnumeratedItems one(2, 0);
    const std::array<uint8_t, 2> item{7, 8};
    one.Append(item.data());
    one.Append(item.data());
    CHECK(one.Take(out.data(), &written) == 0);
    CHECK(written == 1);
}
