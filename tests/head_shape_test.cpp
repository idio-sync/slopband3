// Checks which head shape a whole-body character was bound at (src/Game/head_shape_model.h),
// on bind matrices read from Rock Band 3 Deluxe's own milos.

#include <ostream>  // doctest prints std::string with it
#include <doctest/doctest.h>
#include "src/Game/head_shape_model.h"

using namespace band3::head_shape;

namespace {

// a RndMesh bone offset as its 12 floats: rows x, y, z, then v
Xfm Offset(const float (&f)[12]) {
    Xfm x;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) x.m[r][c] = f[r * 3 + c];
    x.v = {f[9], f[10], f[11]};
    return x;
}

}  // namespace

TEST_CASE("head shape: Rumi (Deluxe, female) was bound at the female head shape") {
    // prefab_fn_rumi2.milo_xbox, Eye.mesh
    const Xfm head = Offset({-0.000088f, -0.000711f, -1.000000f, -1.000000f, -0.000000f, 0.000088f, -0.000000f,
                             0.999999f, -0.000711f, -64.791039f, 1.699376f, -0.005209f});
    const Xfm eye = Offset({-0.999213f, 0.039672f, -0.000418f, -0.000638f, -0.005516f, 0.999985f, 0.039669f,
                            0.999197f, 0.005537f, -1.383499f, -2.078231f, 66.668808f});
    const auto bind = BindInHead(eye, head);
    REQUIRE(bind);
    CHECK(bind->x == doctest::Approx(1.889f).epsilon(0.01));
    CHECK(bind->y == doctest::Approx(3.463f).epsilon(0.01));
    CHECK(bind->z == doctest::Approx(1.260f).epsilon(0.01));
    const auto fit = Nearest(Bone::Eye, true, *bind);
    REQUIRE(fit);
    CHECK(fit->shape == Shape::Female);
    CHECK(fit->distance < 0.05f);
}

TEST_CASE("head shape: Jinu (Deluxe, male, lids only) was bound at the skeleton's rest") {
    // prefab_fn_jinu.milo_xbox, M_MED_BountyPond_Quart_LOD0.006.mesh
    const Xfm head = Offset({-0.000085f, -0.000702f, -1.000000f, -0.000000f, 0.999999f, -0.000702f, 1.000000f,
                             0.000000f, -0.000085f, -65.414192f, 0.713070f, 0.002298f});
    const Xfm lid = Offset({-0.117496f, 0.011146f, 0.993011f, 0.958400f, -0.260644f, 0.116327f, 0.260120f,
                            0.965370f, 0.019942f, -20.146500f, -65.251099f, -0.258710f});
    const auto bind = BindInHead(lid, head);
    REQUIRE(bind);
    const auto fit = Nearest(Bone::Lid, false, *bind);
    REQUIRE(fit);
    CHECK(fit->shape == Shape::Skeleton);
    CHECK(fit->distance < 0.05f);
}

TEST_CASE("head shape: Alula (Deluxe, female) was bound at the skeleton's rest") {
    // prefab_oneshot_alula.milo_xbox, Alula.dmx.003_1.mesh
    const Xfm head = Offset({-0.000068f, -0.000658f, -1.000000f, 1.000000f, 0.000038f, -0.000068f, 0.000038f,
                             -1.000000f, 0.000658f, -63.762562f, 0.037009f, -0.002398f});
    const Xfm eye = Offset({-1.000000f, 0.000045f, -0.000654f, 0.000654f, 0.000038f, -1.000000f, -0.000045f,
                            -1.000000f, -0.000038f, -1.430415f, -3.007216f, 66.584625f});
    const auto bind = BindInHead(eye, head);
    REQUIRE(bind);
    const auto fit = Nearest(Bone::Eye, true, *bind);
    REQUIRE(fit);
    CHECK(fit->shape == Shape::Skeleton);
    CHECK(fit->distance < 0.05f);
}

TEST_CASE("head shape: each face's own position fits it") {
    for (bool female : {false, true})
        for (Bone bone : {Bone::Eye, Bone::Lid})
            for (Shape s : {Shape::Skeleton, Shape::Male, Shape::Female}) {
                const auto fit = Nearest(bone, female, Expected(bone, female, s));
                REQUIRE(fit);
                CHECK(fit->shape == s);
                CHECK(fit->distance == doctest::Approx(0.0f));
            }
}

TEST_CASE("head shape: a bind far from every face, or a singular offset, gives none") {
    CHECK_FALSE(Nearest(Bone::Eye, false, {10.0f, 0.0f, 0.0f}));
    CHECK_FALSE(Nearest(Bone::Eye, false, {NAN, 0.0f, 0.0f}));
    Xfm flat;
    flat.m[2][2] = 0.0f;
    flat.m[2][0] = flat.m[2][1] = 0.0f;
    CHECK_FALSE(BindInHead(flat, Xfm{}));
}

TEST_CASE("head shape: the identity offsets put the bone where the head is") {
    const auto bind = BindInHead(Xfm{}, Xfm{});
    REQUIRE(bind);
    CHECK(bind->x == doctest::Approx(0.0f));
    CHECK(bind->y == doctest::Approx(0.0f));
    CHECK(bind->z == doctest::Approx(0.0f));
}
