// Checks tools/native_view_replay/char_inspect.h, the replay's --pose,
// --dump-draws and --look: a pose file's whole palette or some of its bones
// replace a skinned draw's, and pass to the draws of the same mesh that had
// the same bones (its shadow pass) but no other; a mesh key poses every draw
// of that mesh; a matrix reads from 16 numbers or four rows of four, and a
// wrong count or bone is an error that changes nothing; the posed mesh's
// motion blur object entries are left out; CheckSkin finds the edge a moved
// bone stretches; and the look camera puts its target in the picture's
// middle, the picture's aspect followed, the other cameras' draws left out.

#include <doctest/doctest.h>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include "tools/native_view_replay/char_inspect.h"

using namespace band3::render;

namespace {

Mat4 Ident() {
    Mat4 m{};
    for (int i = 0; i < 4; i++) m.m[i][i] = 1;
    return m;
}

Mat4 Moved(float x, float y, float z) {
    Mat4 m = Ident();
    m.m[3][0] = x;
    m.m[3][1] = y;
    m.m[3][2] = z;
    return m;
}

// a strip of six triangles along x, columns x = 0..3 of two vertices (z 0
// and 1): the last column on bone 1, the rest on bone 0
std::shared_ptr<const Geometry> Strip() {
    auto g = std::make_shared<Geometry>();
    for (int i = 0; i < 8; i++) {
        Vertex v{};
        v.pos[0] = float(i / 2);
        v.pos[2] = float(i % 2);
        v.bone[0] = i < 6 ? 0 : 1;
        v.weight[0] = 1;
        g->verts.push_back(v);
    }
    for (uint16_t c = 0; c < 3; c++) {
        const uint16_t a = c * 2;
        g->indices.insert(g->indices.end(), {a, uint16_t(a + 2), uint16_t(a + 1), uint16_t(a + 1),
                                             uint16_t(a + 2), uint16_t(a + 3)});
    }
    return g;
}

DrawItem Skinned(uint32_t mesh, uint8_t mode, uint32_t target) {
    DrawItem d{};
    d.geom = Strip();
    d.world = d.view_proj = Ident();
    d.bones = {Ident(), Ident()};
    d.mesh = mesh;
    d.draw_mode = mode;
    d.target = target;
    d.cam = 1;
    return d;
}

// a camera at (0,-10,0) looking along +y (Milo: x right, z up), 90 degrees
Mat4 GameCamera() {
    const float eye[3] = {0, -10, 0}, at[3] = {0, 0, 0};
    Mat4 proj{};
    proj.m[0][0] = 1;  // right -> clip x
    proj.m[2][1] = 1.7777778f;  // up -> clip y, 16:9
    proj.m[1][2] = 1;  // forward -> z
    proj.m[3][2] = -0.1f;
    proj.m[1][3] = 1;  // forward -> w
    return freecam::Mul(freecam::View(freecam::LookAt(eye, at)), proj);
}

}  // namespace

TEST_CASE("--pose: a whole palette passes to the shadow pass of the same mesh, not to others") {
    FrameCapture fc;
    fc.draws = {Skinned(0x100, kDrawModeShadowDepth, 0x42), Skinned(0x100, kDrawModeNormal, 0),
                Skinned(0x200, kDrawModeNormal, 0)};
    fc.velocity_objects.resize(2);
    fc.velocity_objects[0].mesh = 0x100;
    fc.velocity_objects[1].mesh = 0x200;
    const std::string pose =
        R"({"draws": {"1": [[1,0,0,0, 0,1,0,0, 0,0,1,0, 5,6,7,1],
                             [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,2,1]]]}})";
    const inspect::PoseResult r = inspect::ApplyPose(fc, pose);
    REQUIRE(r.error.empty());
    CHECK(r.draws_changed == 2);
    CHECK(r.bones_changed == 2);
    for (int i : {0, 1}) {
        CHECK(fc.draws[i].bones[0].m[3][0] == 5);
        CHECK(fc.draws[i].bones[0].m[3][2] == 7);
        CHECK(fc.draws[i].bones[1].m[3][2] == 2);
    }
    CHECK(fc.draws[2].bones[0].m[3][0] == 0);
    REQUIRE(fc.velocity_objects.size() == 1);
    CHECK(fc.velocity_objects[0].mesh == 0x200);
}

TEST_CASE("--pose: one bone of a palette, by mesh; errors change nothing") {
    FrameCapture fc;
    fc.draws = {Skinned(0x100, kDrawModeNormal, 0), Skinned(0x100, kDrawModeShadowDepth, 0x42),
                Skinned(0x200, kDrawModeNormal, 0)};
    fc.draws[2].bones.clear();  // unskinned
    inspect::PoseResult r =
        inspect::ApplyPose(fc, R"({"mesh:100": {"1": [1,0,0,0,0,1,0,0,0,0,1,0,0,3,0,1]}})");
    REQUIRE(r.error.empty());
    CHECK(r.draws_changed == 2);
    CHECK(fc.draws[0].bones[1].m[3][1] == 3);
    CHECK(fc.draws[1].bones[1].m[3][1] == 3);
    CHECK(fc.draws[0].bones[0].m[3][1] == 0);

    const FrameCapture before = fc;
    CHECK_FALSE(inspect::ApplyPose(fc, R"({"0": [[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]]})").error.empty());
    CHECK_FALSE(inspect::ApplyPose(fc, R"({"0": {"2": [1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}})").error.empty());
    CHECK_FALSE(inspect::ApplyPose(fc, R"({"0": {"0": [1,0,0]}})").error.empty());
    CHECK_FALSE(inspect::ApplyPose(fc, R"({"2": {"0": [1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}})").error.empty());
    CHECK_FALSE(inspect::ApplyPose(fc, R"({"7": {}})").error.empty());
    CHECK_FALSE(inspect::ApplyPose(fc, "not json").error.empty());
    CHECK(inspect::SameBones(fc.draws[0].bones, before.draws[0].bones));
}

TEST_CASE("CheckSkin: a bone moved away stretches the edges across it") {
    DrawItem d = Skinned(0x100, kDrawModeNormal, 0);
    inspect::SkinCheck c = inspect::CheckSkin(d, inspect::WorldPositions(d));
    CHECK(c.edges == 13);
    CHECK(c.stretch_max == doctest::Approx(1));
    CHECK(c.over3 == 0);
    CHECK(c.weights_off == 0);
    d.bones[1] = Moved(9, 0, 0);
    c = inspect::CheckSkin(d, inspect::WorldPositions(d));
    CHECK(c.over3 >= 2);
    REQUIRE_FALSE(c.worst.empty());
    CHECK(c.worst[0].stretch > 3);
    CHECK(c.worst[0].bone_a != c.worst[0].bone_b);
}

TEST_CASE("--look: the target lands in the middle, the aspect followed, the HUD left out") {
    FrameCapture fc;
    // two world draws through the game camera, one of another camera (a HUD's)
    fc.draws = {Skinned(0x100, kDrawModeNormal, 0), Skinned(0x101, kDrawModeNormal, 0),
                Skinned(0x300, kDrawModeNormal, 0)};
    fc.draws[0].view_proj = fc.draws[1].view_proj = GameCamera();
    fc.draws[2].cam = 2;
    const float eye[3] = {3, -4, 2}, at[3] = {1, 0, 0.5f};
    const inspect::Look l = inspect::ApplyLook(fc, eye, at, 40, 1.0f);
    REQUIRE(l.ok);
    CHECK(l.moved == 2);
    CHECK(l.emptied == 1);
    CHECK(fc.draws[2].geom->verts.empty());
    CHECK(l.hfov == doctest::Approx(40).epsilon(0.001));
    CHECK(l.vfov == doctest::Approx(40).epsilon(0.001));  // square
    float clip[4];
    freecam::Transform(at, fc.draws[0].view_proj, clip);
    CHECK(clip[3] > 0);
    CHECK(clip[0] / clip[3] == doctest::Approx(0).epsilon(1e-4));
    CHECK(clip[1] / clip[3] == doctest::Approx(0).epsilon(1e-4));

    float e2[3], a2[3];
    std::string err;
    REQUIRE(inspect::FrameDraw(fc, 0, 1, nullptr, 0, 30, 1, e2, a2, err));
    CHECK(a2[0] == doctest::Approx(3));  // bone 1 leads the last column, at x 3
    CHECK(a2[2] == doctest::Approx(0.5f));
    CHECK_FALSE(inspect::FrameDraw(fc, 0, 5, nullptr, 0, 30, 1, e2, a2, err));
}

TEST_CASE("--dump-draws: a matrix written reads back as the same floats") {
    FrameCapture fc;
    fc.draws = {Skinned(0x100, kDrawModeNormal, 0)};
    fc.draws[0].bones[1].m[2][1] = 0.123456789f;
    fc.draws[0].bones[1].m[3][0] = -1234.56789f;
    std::FILE* f = std::tmpfile();
    REQUIRE(f);
    CHECK(inspect::WriteDrawsJson(f, fc, "x.cap", true) == 1);
    std::rewind(f);
    std::string text;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) text.append(buf, n);
    std::fclose(f);
    const auto doc = band3::json::Parse(text);
    REQUIRE(doc);
    const auto& d = (*doc)["draws"].Items().at(0);
    CHECK(d["mesh"].Text() == "0x00000100");
    CHECK(d["rest"].Items().size() == 8);
    Mat4 m{};
    REQUIRE(inspect::ParseMatrix(d["bone_matrices"].Items().at(1), m));
    CHECK(std::memcmp(&m, &fc.draws[0].bones[1], sizeof(Mat4)) == 0);
}
