// Checks src/Render/song_memory.h: when the GPU memory a song needs is taken,
// opened and given back, and that each block SDL filled keeps a texture.

#include <doctest/doctest.h>

#include <vector>

#include "src/Render/song_memory.h"

using namespace band3::render::song_memory;

TEST_CASE("a song's memory is taken once its buffers are made, opened, then given back") {
    Plan p;
    CHECK(p.Next(false, true, 0) == Step::kNone);
    CHECK(p.Next(true, false, 1) == Step::kNone);
    CHECK(p.Next(true, true, 2) == Step::kTake);
    CHECK(p.Next(true, true, 2 + kHoldSeconds / 2) == Step::kSettle);
    CHECK(p.Next(true, true, 2 + kHoldSeconds) == Step::kOpen);
    CHECK(p.Next(true, true, 100) == Step::kNone);
    CHECK(p.Next(false, true, 101) == Step::kGiveBack);
    CHECK(p.Next(false, true, 102) == Step::kNone);
    // the next song's
    CHECK(p.Next(true, true, 103) == Step::kTake);
    // left before it was opened
    CHECK(p.Next(false, true, 103.1) == Step::kGiveBack);
}

TEST_CASE("a song's memory that can't be had isn't tried again until the next song") {
    Plan p;
    CHECK(p.Next(true, true, 0) == Step::kTake);
    p.Failed();
    CHECK(p.Next(true, true, 10) == Step::kNone);
    CHECK(p.Next(false, true, 11) == Step::kNone);
    CHECK(p.Next(true, true, 12) == Step::kTake);
}

TEST_CASE("every block a fill takes keeps one texture, whatever gaps came first") {
    for (const Fill& f : kFills) {
        for (uint32_t in_gaps = 0; in_gaps < f.count(); in_gaps++) {
            std::vector<uint32_t> kept((f.count() - in_gaps + f.per_block - 1) / f.per_block);
            for (uint32_t i = in_gaps; i < f.count(); i++)
                if (Stays(f, i)) kept[(i - in_gaps) / f.per_block]++;
            for (uint32_t k : kept) CHECK(k == 1);
        }
    }
}

TEST_CASE("a fill's textures are of the size SDL puts in the blocks they're for") {
    // SDL_gpu's Vulkan: 16 MB blocks for up to 2 MB, else multiples of 64 MB
    CHECK(kFills[0].edge * kFills[0].edge > 2u << 20);
    CHECK(kFills[0].edge * kFills[0].edge * kFills[0].per_block == 64u << 20);
    CHECK(kFills[1].edge * kFills[1].edge <= 2u << 20);
    CHECK(kFills[1].edge * kFills[1].edge * kFills[1].per_block == 16u << 20);
}

TEST_CASE("a replaced mesh arena is the next spare unless the arena grew") {
    CHECK(KeepAsSpare(72, 18, 72, 18));
    CHECK(KeepAsSpare(108, 18, 72, 18));
    CHECK_FALSE(KeepAsSpare(72, 18, 108, 18));
    CHECK_FALSE(KeepAsSpare(72, 18, 72, 27));
}
