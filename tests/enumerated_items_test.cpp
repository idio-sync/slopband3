// Checks the items band3 serves for a content enumerator it took over
// (src/Content/enumerated_items.h), as v0.11's StaticItemList::Write hands them out.

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <memory>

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

// v0.11 hands a closed handle out again, often with its guest block at the
// same address, so only a close tells a new enumerator from the one served
TEST_CASE("a served enumerator's handle closed and made again isn't served") {
    band3::content::ServedEnumerators served;
    auto items = std::make_shared<EnumeratedItems>(4, 1);
    served.Add(0xF8000010, 0x40001000, items);
    CHECK(served.Find(0xF8000010, 0x40001000).get() == items.get());
    CHECK(served.Find(0xF8000010, 0x40002000).get() == nullptr);  // another object's block
    CHECK(served.Find(0xF8000010, 0x40001000).get() == nullptr);  // and forgotten since
    served.Add(0xF8000010, 0x40001000, items);
    served.Close(0xF8000010);
    CHECK(served.Find(0xF8000010, 0x40001000).get() == nullptr);
    served.Close(0xF8000014);  // never served: nothing happens
}

// RB3 reads its cross-title (DLC) lists through XAM's app message 0x2000E
// (XamAppEnumerateContentAggregate), one item a call into a cleared buffer,
// as v0.11's XAMApp answers it, not through XamEnumerate
TEST_CASE("an aggregate read hands out one item a call, then no more files") {
    EnumeratedItems items(4, 2);
    for (uint8_t i = 1; i <= 2; i++) {
        const std::array<uint8_t, 4> item{i, i, i, i};
        items.Append(item.data());
    }
    std::array<uint8_t, 8> out{};
    out.fill(0xEE);
    uint32_t length = 99;
    CHECK(items.TakeAggregate(out.data(), uint32_t(out.size()), &length) == 0);
    CHECK(length == 1);
    CHECK(out == std::array<uint8_t, 8>{1, 1, 1, 1, 0, 0, 0, 0});

    out.fill(0xEE);
    CHECK(items.TakeAggregate(out.data(), uint32_t(out.size()), &length) == 0);
    CHECK(length == 1);
    CHECK(out == std::array<uint8_t, 8>{2, 2, 2, 2, 0, 0, 0, 0});

    out.fill(0xEE);
    CHECK(items.TakeAggregate(out.data(), uint32_t(out.size()), &length) == EnumeratedItems::kENoMoreFiles);
    CHECK(length == 0);
    CHECK(out == std::array<uint8_t, 8>{});
}

TEST_CASE("an aggregate read into a buffer too small for an item writes nothing") {
    EnumeratedItems items(8, 1);
    const std::array<uint8_t, 8> item{1, 2, 3, 4, 5, 6, 7, 8};
    items.Append(item.data());
    std::array<uint8_t, 4> out{9, 9, 9, 9};
    uint32_t length = 99;
    CHECK(items.TakeAggregate(out.data(), uint32_t(out.size()), &length) == EnumeratedItems::kEInvalidArg);
    CHECK(out == std::array<uint8_t, 4>{9, 9, 9, 9});
    CHECK(length == 0);
    // the item is still there for a call that has room
    std::array<uint8_t, 8> room{};
    CHECK(items.TakeAggregate(room.data(), uint32_t(room.size()), &length) == 0);
    CHECK(room == item);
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
