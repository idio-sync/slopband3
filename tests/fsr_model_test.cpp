// Checks src/Render/fsr_model.h: when native_fsr scales the picture up, its
// sharpness in RCAS's stops, and the EASU and RCAS constants as AMD's
// ffx_fsr1.h's FsrEasuCon and FsrRcasCon make them.

#include <doctest/doctest.h>
#include <bit>
#include <cstdint>
#include "src/Render/fsr_model.h"

using namespace band3::render::fsr;

namespace {

float F(uint32_t bits) { return std::bit_cast<float>(bits); }

}  // namespace

TEST_CASE("FSR scales a picture smaller than the window each way, never a larger one") {
    CHECK(Upscales(1920, 1080, 3840, 2160));
    // a capped 21:9 picture: smaller each way
    CHECK(Upscales(2520, 1080, 5040, 2160));
    // the window's size: nothing to scale
    CHECK_FALSE(Upscales(3840, 2160, 3840, 2160));
    // supersampled, larger than the window: the presenter scales it down
    CHECK_FALSE(Upscales(5760, 3240, 3840, 2160));
    // smaller one way only (a picture CapHeight's rounding left wider): no
    CHECK_FALSE(Upscales(3840, 1080, 3840, 2160));
    CHECK_FALSE(Upscales(0, 0, 3840, 2160));
}

TEST_CASE("native_fsr_sharpness's percent is RCAS's stops, 100 its sharpest") {
    CHECK(SharpnessStops(100) == 0.0f);
    CHECK(SharpnessStops(90) == doctest::Approx(0.2f));  // AMD's suggested default
    CHECK(SharpnessStops(50) == 1.0f);
    CHECK(SharpnessStops(0) == 2.0f);
    CHECK(SharpnessStops(-5) == 2.0f);
    CHECK(SharpnessStops(150) == 0.0f);
}

TEST_CASE("EASU's constants are FsrEasuCon's for 1920x1080 up to 3840x2160") {
    const Uniforms u = EasuConstants(1920, 1080, 3840, 2160);
    // output pixel to input pixel: half each way, centres matched
    CHECK(F(u.con[0][0]) == 0.5f);
    CHECK(F(u.con[0][1]) == 0.5f);
    CHECK(F(u.con[0][2]) == doctest::Approx(-0.25));
    CHECK(F(u.con[0][3]) == doctest::Approx(-0.25));
    CHECK(F(u.con[1][0]) == doctest::Approx(1.0 / 1920));
    CHECK(F(u.con[1][1]) == doctest::Approx(1.0 / 1080));
    CHECK(F(u.con[1][2]) == doctest::Approx(1.0 / 1920));
    CHECK(F(u.con[1][3]) == doctest::Approx(-1.0 / 1080));
    CHECK(F(u.con[2][0]) == doctest::Approx(-1.0 / 1920));
    CHECK(F(u.con[2][1]) == doctest::Approx(2.0 / 1080));
    CHECK(F(u.con[2][2]) == doctest::Approx(1.0 / 1920));
    CHECK(F(u.con[2][3]) == doctest::Approx(2.0 / 1080));
    CHECK(F(u.con[3][0]) == 0.0f);
    CHECK(F(u.con[3][1]) == doctest::Approx(4.0 / 1080));
    CHECK(u.con[3][2] == 0u);
    CHECK(u.con[3][3] == 0u);
}

TEST_CASE("EASU's constants follow a ratio that isn't whole") {
    // a 720p cap in a 1080p window
    const Uniforms u = EasuConstants(1280, 720, 1920, 1080);
    CHECK(F(u.con[0][0]) == doctest::Approx(2.0 / 3));
    CHECK(F(u.con[0][1]) == doctest::Approx(2.0 / 3));
    CHECK(F(u.con[0][2]) == doctest::Approx(1.0 / 3 - 0.5));
    CHECK(F(u.con[0][3]) == doctest::Approx(1.0 / 3 - 0.5));
}

TEST_CASE("RCAS's constant is 2^-stops, the 16-bit path's left 0") {
    CHECK(F(RcasConstants(0.0f).con[0][0]) == 1.0f);
    CHECK(F(RcasConstants(1.0f).con[0][0]) == 0.5f);
    CHECK(F(RcasConstants(2.0f).con[0][0]) == 0.25f);
    CHECK(F(RcasConstants(-1.0f).con[0][0]) == 1.0f);
    CHECK(RcasConstants(0.2f).con[0][1] == 0u);
}
