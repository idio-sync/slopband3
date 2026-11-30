// Which meshes have has_ao_calculation without a bake (src/Game/unbaked_ao_model.h).

#include <doctest/doctest.h>
#include <limits>
#include <vector>
#include "src/Game/unbaked_ao_model.h"

using band3::unbaked_ao::IsUnbaked;
using band3::unbaked_ao::IsUnbakedPacked;

TEST_CASE("packed colours: glTFMilo's 0xFFFFFFFF is unbaked, a bake isn't") {
    // Fry's Body.001.mesh as read (36-byte vertices, colour at +12)
    const uint32_t white[3] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    CHECK(IsUnbakedPacked(white, 3));
    // a baked vertex: red at most 0.886 (226), the rest about 128
    const uint32_t baked[2] = {0xFFFFFFFFu, 0xE2807F84u};
    CHECK_FALSE(IsUnbakedPacked(baked, 2));
    // Deluxe's AO-off meshes are 0x01010101: not white either
    const uint32_t ones[1] = {0x01010101u};
    CHECK_FALSE(IsUnbakedPacked(ones, 1));
    CHECK_FALSE(IsUnbakedPacked(white, 0));
    CHECK_FALSE(IsUnbakedPacked(nullptr, 3));
}

TEST_CASE("glTFMilo's white vertex colours are unbaked") {
    // Fry's Body.001.mesh: every vertex 0xFFFFFFFF, i.e. 255/255
    const std::vector<float> white(4 * 3, 255.0f / 255.0f);
    CHECK(IsUnbaked(white.data(), 3));
    // the same bytes read as b * (1/255) come out a hair under 1
    const std::vector<float> scaled(4 * 3, 255.0f * (1.0f / 255.0f));
    CHECK(IsUnbaked(scaled.data(), 3));
}

TEST_CASE("a real bake is never all white") {
    // an unoccluded vertex: red 0.886, the linear terms 0.5 + 0.5 * 1.023 n (n = +z)
    const float open[4] = {0.886f, 0.5f, 0.5f, 1.0f};
    CHECK_FALSE(IsUnbaked(open, 1));
    // a white vertex among baked ones
    const float mixed[8] = {1, 1, 1, 1, 0.49f, 0.51f, 0.43f, 0.55f};
    CHECK_FALSE(IsUnbaked(mixed, 2));
    // 254/255 in one channel
    const float almost[4] = {1, 1, 254.0f / 255.0f, 1};
    CHECK_FALSE(IsUnbaked(almost, 1));
}

TEST_CASE("no vertices, or no colours, aren't unbaked") {
    const float one[4] = {1, 1, 1, 1};
    CHECK_FALSE(IsUnbaked(one, 0));
    CHECK_FALSE(IsUnbaked(nullptr, 4));
    // NaN isn't white
    const float nan[4] = {1, 1, 1, std::numeric_limits<float>::quiet_NaN()};
    CHECK_FALSE(IsUnbaked(nan, 1));
}
