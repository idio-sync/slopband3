// Checks the custom character bone lengths sidecar (src/Game/custom_character_lengths_model.h).

#include <ostream>  // doctest prints std::string with it
#include <doctest/doctest.h>
#include <string>
#include "src/Game/custom_character_lengths_model.h"

using namespace band3::custom_character_lengths;

TEST_CASE("custom character lengths: a file as tools/gh2/lengths.py writes it") {
    const auto p = Parse(
        "# prefab_gh3_axel_1.glb, full set\n"
        "# joint local translation (x y z, inches) in its RB3 parent's frame: tools/gh2/lengths.py\n"
        "band3-lengths 1\n"
        "bone_pelvis.mesh -0.0000 0.9700 36.2500\n"
        "bone_L-upperArm.mesh 11.9600 -0.0000 0.0000\r\n"
        "bone_R-thigh.mesh -1.4000 0.5400 -3.6900\n");
    CHECK(p.magic);
    CHECK(p.bad_lines == 0);
    REQUIRE(p.joints.size() == 3);
    CHECK(p.joints[0].name == "bone_pelvis.mesh");
    CHECK(p.joints[0].z == doctest::Approx(36.25f));
    CHECK(p.joints[1].name == "bone_L-upperArm.mesh");
    CHECK(p.joints[1].x == doctest::Approx(11.96f));
    CHECK(p.joints[2].x == doctest::Approx(-1.4f));
    CHECK(p.joints[2].z == doctest::Approx(-3.69f));
}

TEST_CASE("custom character lengths: no magic line, nothing") {
    CHECK_FALSE(Parse("bone_pelvis.mesh 0 0 36\n").magic);
    CHECK(Parse("bone_pelvis.mesh 0 0 36\n").joints.empty());
    CHECK(Parse("band3-lengths 2\nbone_pelvis.mesh 0 0 36\n").joints.empty());
    CHECK(Parse("").joints.empty());
    CHECK(Parse("# only a comment\n\n").joints.empty());
}

TEST_CASE("custom character lengths: bad lines are skipped and counted") {
    const auto p = Parse(
        "band3-lengths 1\n"
        "bone_spine1.mesh 3.35 -0.03 0\n"
        "bone_spine2.mesh 5.12 0\n"             // two numbers
        "bone_spine3.mesh 5.12 0 0 7\n"         // four
        "spine3 5 0 0\n"                         // not a bone_*.mesh
        "bone_neck.mesh nan 0 0\n"               // not a number
        "bone_neck.mesh inf 0 0\n"
        "bone_neck.mesh 0x10 0 0\n"
        "bone_head.mesh 500 0 0\n"               // farther than kMaxOffset
        "bone_spine1.mesh 9 9 9\n"               // named twice: the first wins
        "bone_a/../b.mesh 1 1 1\n"
        "bone_neck.mesh 12.18 -1.25 0\n");
    CHECK(p.bad_lines == 9);
    REQUIRE(p.joints.size() == 2);
    CHECK(p.joints[0].name == "bone_spine1.mesh");
    CHECK(p.joints[0].x == doctest::Approx(3.35f));
    CHECK(p.joints[1].name == "bone_neck.mesh");
}

TEST_CASE("custom character lengths: numbers") {
    auto j = ParseLine("bone_x.mesh 1e1 -2.5E-1 +.5");
    REQUIRE(j);
    CHECK(j->x == doctest::Approx(10.0f));
    CHECK(j->y == doctest::Approx(-0.25f));
    CHECK(j->z == doctest::Approx(0.5f));
    CHECK_FALSE(ParseLine("bone_x.mesh . 0 0"));
    CHECK_FALSE(ParseLine("bone_x.mesh 1e 0 0"));
    CHECK_FALSE(ParseLine("bone_x.mesh 1.2.3 0 0"));
    CHECK(ParseLine("bone_x.mesh\t1\t2\t3"));
}

TEST_CASE("custom character lengths: joint names") {
    CHECK(IsJointName("bone_L-upperArm.mesh"));
    CHECK(IsJointName("bone_pelvis.mesh"));
    CHECK_FALSE(IsJointName("bone_.mesh"));
    CHECK_FALSE(IsJointName("pelvis.mesh"));
    CHECK_FALSE(IsJointName("bone_pelvis"));
    CHECK_FALSE(IsJointName("bone_pel vis.mesh"));
    CHECK_FALSE(IsJointName(std::string("bone_") + std::string(39, 'a') + ".mesh"));
    CHECK(IsJointName(std::string("bone_") + std::string(38, 'a') + ".mesh"));
}

TEST_CASE("custom character lengths: at most kMaxJoints") {
    std::string text = "band3-lengths 1\n";
    for (size_t i = 0; i < kMaxJoints + 5; i++) text += "bone_j" + std::to_string(i) + ".mesh 1 0 0\n";
    const auto p = Parse(text);
    CHECK(p.joints.size() == kMaxJoints);
    CHECK(p.bad_lines == 5);
}

TEST_CASE("custom character lengths: a blink scale") {
    const auto p = Parse(
        "# prefab_gh2_goth2: full set, female rest\n"
        "band3-lengths 1\n"
        "blink_scale 2.5000\n"
        "bone_pelvis.mesh 0 1 36\n");
    CHECK(p.bad_lines == 0);
    REQUIRE(p.blink_scale);
    CHECK(*p.blink_scale == doctest::Approx(2.5f));
    REQUIRE(p.joints.size() == 1);
    CHECK(ScaledBlinkWeight(0.4f, p.blink_scale) == doctest::Approx(1.0f));
}

TEST_CASE("custom character lengths: no blink scale, the game's blink") {
    const auto p = Parse("band3-lengths 1\nbone_pelvis.mesh 0 1 36\n");
    CHECK_FALSE(p.blink_scale);
    CHECK(ScaledBlinkWeight(0.4f, p.blink_scale) == 0.4f);
    // before the magic line it isn't read
    CHECK_FALSE(Parse("blink_scale 2\nband3-lengths 1\n").blink_scale);
}

TEST_CASE("custom character lengths: bad blink scales are skipped and counted") {
    const auto p = Parse(
        "band3-lengths 1\n"
        "blink_scale\n"            // no scale
        "blink_scale 0\n"          // below kMinBlinkScale
        "blink_scale -2\n"
        "blink_scale 7\n"          // above kMaxBlinkScale
        "blink_scale nan\n"
        "blink_scale 2 3\n"        // two numbers
        "blink_scales 2\n"         // not the key
        "blink_scale 1.75\n"
        "blink_scale 3\n");        // a second one: the first wins
    CHECK(p.bad_lines == 8);
    REQUIRE(p.blink_scale);
    CHECK(*p.blink_scale == doctest::Approx(1.75f));
    CHECK(ParseBlinkScale("blink_scale\t6"));
    CHECK(ParseBlinkScale("blink_scale 0.1"));
    CHECK_FALSE(ParseBlinkScale("bone_x.mesh 1 2 3"));
}

TEST_CASE("custom character lengths: a drum seat") {
    const auto p = Parse(
        "# prefab_gh3_midori_1: full set, female rest\n"
        "band3-lengths 1\n"
        "# drum_seat: RB3's FK kick toe lies +7.25 in ahead of and -2.09 in above this character's\n"
        "drum_seat 3.2500 1.5000\n"
        "bone_pelvis.mesh 0 0 39.33\n");
    CHECK(p.bad_lines == 0);
    REQUIRE(p.drum_seat);
    CHECK(p.drum_seat->forward == doctest::Approx(3.25f));
    CHECK(p.drum_seat->down == doctest::Approx(1.5f));
    REQUIRE(p.joints.size() == 1);
    const auto moved = SeatedPelvis({0.5f, -0.4f, 30.2f}, *p.drum_seat);
    CHECK(moved.x == doctest::Approx(0.5f));
    CHECK(moved.y == doctest::Approx(2.85f));
    CHECK(moved.z == doctest::Approx(28.7f));
    CHECK_FALSE(Parse("band3-lengths 1\nbone_pelvis.mesh 0 1 36\n").drum_seat);
}

TEST_CASE("custom character lengths: bad drum seats are skipped and counted") {
    const auto p = Parse(
        "band3-lengths 1\n"
        "drum_seat\n"              // no numbers
        "drum_seat 2\n"            // one
        "drum_seat 2 1 0\n"        // three
        "drum_seat 9 1\n"          // past kMaxDrumSeat
        "drum_seat 2 -9\n"
        "drum_seat nan 1\n"
        "drum_seats 2 1\n"         // not the key
        "drum_seat -1.5 0.75\n"
        "drum_seat 3 3\n");        // a second one: the first wins
    CHECK(p.bad_lines == 8);
    REQUIRE(p.drum_seat);
    CHECK(p.drum_seat->forward == doctest::Approx(-1.5f));
    CHECK(p.drum_seat->down == doctest::Approx(0.75f));
    CHECK(ParseDrumSeat("drum_seat\t8\t-8"));
    CHECK_FALSE(ParseDrumSeat("blink_scale 2"));
}

TEST_CASE("custom character lengths: the sidecar's path") {
    CHECK(SidecarPath("char/main/custom/characters", "prefab_gh3_axel_1") ==
          "char/main/custom/characters/gen/prefab_gh3_axel_1.lengths");
}
