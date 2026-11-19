// Checks the test harness's recording of the game's mix (src/Audio/mix_recorder.h):
// XAudio's six planes to stereo, and the recording's length.

#include <doctest/doctest.h>
#include <cstring>
#include <vector>
#include "src/Audio/mix_recorder.h"

using namespace band3::audio;

TEST_CASE("a 5.1 block folds to stereo, the LFE left out") {
    std::vector<float> planes(6 * kMixBlockFrames, 0.0f);
    for (size_t i = 0; i < kMixBlockFrames; ++i) {
        planes[i] = 0.5f;                            // FL
        planes[kMixBlockFrames + i] = -0.25f;        // FR
        planes[2 * kMixBlockFrames + i] = 0.1f;      // C
        planes[3 * kMixBlockFrames + i] = 0.9f;      // LFE
        planes[4 * kMixBlockFrames + i] = 0.2f;      // BL
        planes[5 * kMixBlockFrames + i] = 0.0f;      // BR
    }
    std::vector<float> out;
    DownmixBlock(planes.data(), out);
    REQUIRE(out.size() == 2 * kMixBlockFrames);
    CHECK(out[0] == doctest::Approx(0.5 + 0.70710678 * 0.3));
    CHECK(out[1] == doctest::Approx(-0.25 + 0.70710678 * 0.1));
    CHECK(out[2 * kMixBlockFrames - 1] == doctest::Approx(out[1]));
}

TEST_CASE("a recording keeps the frames asked for") {
    std::vector<uint8_t> block(6 * kMixBlockFrames * 4, 0);
    StartMixRecording(0.01);   // 480 frames: two blocks
    CHECK_FALSE(MixRecordingDone());
    NoteMixBlock(block.data());
    CHECK_FALSE(MixRecordingDone());
    NoteMixBlock(block.data());
    CHECK(MixRecordingDone());
    StartMixRecording(0);
    CHECK(MixRecordingDone());
}
