// Checks the envelope generator's delete rule (src/Hooks/voice_gc.h): a delete
// while XAudio2 still holds it only drops the game's reference.

#include <doctest/doctest.h>
#include <bit>
#include <cstdint>
#include "src/Hooks/voice_gc.h"

using namespace band3::voice_gc;

namespace {

// a reference count as the guest stores it: big-endian
uint32_t Guest(uint32_t refs) { return std::byteswap(refs); }

}  // namespace

TEST_CASE("voice_gc: a delete with only the game's reference left runs") {
    CHECK(Decide(kDeleteMemory, 1) == Delete::kRun);
}

TEST_CASE("voice_gc: Release's delete at a count of 0 runs") {
    CHECK(Decide(kDeleteMemory, 0) == Delete::kRun);
}

TEST_CASE("voice_gc: a delete while XAudio2 holds it becomes a release") {
    CHECK(Decide(kDeleteMemory, 2) == Delete::kRelease);
    CHECK(Decide(kDeleteMemory, 3) == Delete::kRelease);
}

TEST_CASE("voice_gc: the destructor without delete always runs") {
    CHECK(Decide(0, 2) == Delete::kRun);
}

TEST_CASE("voice_gc: dropping a reference leaves the guest's count one lower") {
    uint32_t word = Guest(2);
    CHECK(DropReference(&word, kDeleteMemory) == Delete::kRelease);
    CHECK(word == Guest(1));
}

TEST_CASE("voice_gc: with one reference left the count is left alone") {
    uint32_t word = Guest(1);
    CHECK(DropReference(&word, kDeleteMemory) == Delete::kRun);
    CHECK(word == Guest(1));
}

TEST_CASE("voice_gc: after the release, XAudio2's Release reaches 0 and runs the delete") {
    uint32_t word = Guest(2);
    REQUIRE(DropReference(&word, kDeleteMemory) == Delete::kRelease);
    word = Guest(std::byteswap(word) - 1);  // CXAPOBase::Release
    CHECK(DropReference(&word, kDeleteMemory) == Delete::kRun);
}
