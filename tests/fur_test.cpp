// Fur (ShaderType 8) as RB3's own shaders draw it: DeformFur against the vertex
// shader's microcode, a shell decoded from its mesh, FurPixel, and PackShade's
// registers. The reference values and the formulas' check against the
// microcode are tools/shaders/research/fur.py's.

#include <doctest/doctest.h>
#include <memory>
#include "src/Render/deferred_decode.h"
#include "src/Render/shade_model.h"
#include "src/Render/soft_raster.h"

using namespace band3::render;
using namespace band3::render::shade;

namespace {

struct FurCase {
    float pos[3], nrm[3], weight[4];
    uint8_t bone[4];
    float lag[4];          // VS c50
    float height;          // VS c51.x
    float rows[2 * 3 * 12];  // VS c92..: 3 bones now, then lagging
    float want[3];         // o1, the world position
};

// python tools/shaders/research/fur.py --cases
constexpr FurCase kFurCases[] = {
    {{-0.013f, -0.34f, -0.744f}, {-0.487f, -0.824f, 0.078f}, {0.5f, 0.25f, 0.125f, 0.125f},
     {2, 2, 1, 1},
     {1.035f, 0.968f, 0.756f, 0.859f}, 0.315f,
     {0.703f, -0.093f, -0.209f, -0.323f, -0.484f, -0.951f, 0.293f, -0.167f, 0.141f, -0.875f,
      -0.29f, -0.723f, -0.75f, -0.482f, 0.658f, -0.204f, -0.198f, 0.225f, -0.533f, -0.985f,
      0.057f, 0.002f, 0.298f, -0.123f, 0.373f, 0.463f, -0.523f, -0.01f, -0.042f, -0.55f,
      -0.176f, 0.121f, 0.814f, 0.835f, -0.45f, 0.293f, -0.904f, -0.857f, 0.023f, 0.755f,
      -0.681f, 0.532f, 0.766f, -0.376f, 0.385f, 0.698f, -0.257f, 0.403f, 0.473f, 0.189f, 0.713f,
      0.793f, 0.92f, 0.142f, -0.647f, -0.499f, -0.565f, 0.139f, 0.516f, -0.896f, 0.363f, 0.434f,
      -0.304f, 0.03f, -0.67f, 0.46f, -0.919f, 0.962f, 0.616f, 0.257f, -0.465f, 0.826f},
     {0.04473338f, 1.176561f, -0.4322672f}},
    {{-0.399f, 0.133f, 0.759f}, {-0.821f, 0.86f, 0.143f}, {0.5f, 0.25f, 0.125f, 0.125f},
     {1, 0, 1, 2},
     {1.231f, 1.347f, 0.158f, 0.8f}, 0.156f,
     {-0.071f, -0.41f, -0.979f, 0.115f, 0.934f, -0.267f, 0.076f, -0.235f, -0.114f, 0.741f,
      -0.383f, 0.298f, -0.032f, 0.077f, 0.829f, -0.847f, 0.649f, -0.392f, 0.293f, 0.592f,
      0.307f, -0.214f, 0.681f, -0.814f, 0.267f, -0.218f, 0.061f, 0.702f, 0.596f, 0.258f,
      -0.384f, -0.534f, -0.085f, -0.536f, -0.445f, 0.916f, -0.776f, 0.637f, -0.242f, -0.271f,
      -0.363f, -0.845f, -0.085f, -0.667f, -0.116f, -0.416f, 0.789f, 0.843f, -0.116f, 0.279f,
      0.859f, -0.348f, -0.801f, -0.524f, -0.621f, 0.357f, -0.252f, -0.288f, 0.59f, -0.534f,
      0.617f, 0.266f, -0.199f, 0.647f, -0.315f, 0.757f, 0.852f, 0.005f, 0.38f, 0.898f, 0.485f,
      0.502f},
     {0.2585079f, -0.106915f, -0.1560305f}},
    {{0.953f, -0.46f, -0.754f}, {0.464f, -0.318f, 0.291f}, {1, 0, 0, 0},
     {0, 2, 2, 2},
     {1.471f, 1.404f, 0.821f, 0.786f}, 0.287f,
     {-0.408f, 0.411f, -0.174f, 0.707f, 0.169f, -0.466f, -0.565f, -0.954f, -0.041f, -0.234f,
      -0.656f, -0.279f, -0.356f, 0.548f, -0.713f, 0.982f, -0.041f, 0.198f, -0.064f, 0.669f,
      0.643f, 0.114f, -0.037f, 0.441f, 0.713f, -0.199f, 0.467f, 0.921f, -0.065f, -0.541f,
      -0.53f, 0.435f, 0.351f, 0.917f, 0.708f, -0.516f, -0.408f, 0.411f, -0.174f, 0.707f, 0.169f,
      -0.466f, -0.565f, -0.954f, -0.041f, -0.234f, -0.656f, -0.279f, -0.356f, 0.548f, -0.713f,
      0.982f, -0.041f, 0.198f, -0.064f, 0.669f, 0.643f, 0.114f, -0.037f, 0.441f, 0.713f,
      -0.199f, 0.467f, 0.921f, -0.065f, -0.541f, -0.53f, 0.435f, 0.351f, 0.917f, 0.708f,
      -0.516f},
     {0.1940986f, -0.1414633f, -0.6508962f}},
    {{-0.069f, -0.689f, -0.567f}, {0.894f, -0.59f, -0.824f}, {0.5f, 0.25f, 0.125f, 0.125f},
     {0, 0, 0, 1},
     {0.448f, 0.002f, 0.686f, 0.37f}, 0.902f,
     {0.757f, -0.731f, -0.137f, -0.371f, 0.2f, -0.021f, 0.877f, -0.252f, -0.888f, 0.395f,
      -0.698f, 0.263f, 0.012f, 0.821f, 0.11f, 0.242f, -0.474f, 0.103f, -0.492f, 0.501f, 0.034f,
      -0.732f, -0.531f, -0.258f, 0.474f, -0.641f, 0.427f, 0.31f, -0.83f, 0.336f, -0.818f,
      -0.75f, 0.188f, -0.523f, 0.754f, -0.039f, -0.353f, 0.593f, -0.941f, 0.45f, -0.893f,
      -0.698f, 0.904f, 0.362f, -0.554f, -0.768f, 0.945f, 0.33f, 0.641f, -0.72f, 0.25f, -0.291f,
      -0.53f, -0.333f, 0.228f, -0.303f, -0.229f, -0.727f, 0.662f, 0.296f, 0.609f, -0.133f,
      0.703f, 0.035f, 0.185f, 0.147f, 0.48f, -0.209f, -0.806f, -0.934f, -0.595f, -0.921f},
     {1.031647f, -1.008301f, 0.07806741f}},
    {{0.719f, 0.697f, -0.572f}, {0.098f, -0.837f, 0.045f}, {1, 0, 0, 0},
     {2, 0, 1, 2},
     {1.36f, 1.334f, 0.754f, -0.002f}, 0.602f,
     {0.299f, 0.596f, -0.867f, -0.737f, -0.781f, 0.206f, 0.439f, -0.69f, 0.01f, -0.773f, 0.375f,
      0.558f, -0.827f, 0.96f, 0.33f, -0.75f, -0.298f, -0.684f, 0.456f, 0.833f, -0.65f, -0.632f,
      0.258f, 0.719f, 0.478f, -0.084f, -0.779f, 0.228f, -0.089f, 0.608f, 0.144f, 0.468f, 0.942f,
      0.252f, 0.823f, -0.452f, -0.997f, 0.765f, -0.94f, 0.987f, -0.089f, -0.877f, -0.451f,
      0.443f, -0.232f, 0.248f, -0.796f, 0.671f, -0.254f, 0.666f, -0.705f, 0.335f, -0.062f,
      -0.191f, -0.961f, 0.063f, 0.676f, -0.792f, -0.108f, -0.975f, 0.988f, 0.939f, 0.357f,
      -0.04f, -0.859f, -0.758f, 0.41f, 0.589f, 0.978f, 0.723f, -0.124f, -0.489f},
     {1.159604f, -0.979771f, 0.5942765f}},
    {{-0.93f, 0.873f, -0.696f}, {-0.747f, -0.238f, -0.678f}, {0.5f, 0.25f, 0.125f, 0.125f},
     {2, 1, 0, 0},
     {0.027f, 0.481f, 0.308f, 0.387f}, 0.622f,
     {0.258f, -0.002f, 0.308f, -0.318f, 0.157f, 0.473f, -0.277f, 0.201f, -0.087f, -0.06f,
      -0.233f, 0.093f, 0.419f, -0.653f, -0.708f, 0.646f, -0.823f, 0.586f, 0.518f, -0.565f,
      0.272f, -0.493f, 0.763f, -0.605f, -0.769f, -0.927f, 0.437f, -0.576f, -0.371f, 0.954f,
      0.472f, 0.475f, 0.152f, 0.281f, -0.978f, 0.625f, -0.342f, 0.709f, -0.171f, 0.823f,
      -0.999f, 0.961f, -0.808f, 0.022f, -0.037f, 0.973f, 0.434f, 0.964f, 0.812f, -0.15f,
      -0.704f, -0.708f, 0.419f, 0.903f, 0.33f, -0.308f, 0.194f, 0.314f, -0.494f, 0.388f,
      -0.602f, -0.944f, -0.871f, -0.023f, 0.392f, -0.549f, -0.206f, 0.386f, -0.474f, 0.045f,
      0.206f, -0.188f},
     {-0.0777796f, 0.6253497f, 0.5508001f}},
};

FurShell Shell(const FurCase& c) {
    FurShell f;
    f.bones = 3;
    f.rows.assign(std::begin(c.rows), std::end(c.rows));
    std::copy(std::begin(c.lag), std::end(c.lag), f.lag);
    f.height = c.height;
    return f;
}

Vertex Vert(const FurCase& c) {
    Vertex v{};
    for (int i = 0; i < 3; i++) v.pos[i] = c.pos[i], v.nrm[i] = c.nrm[i];
    for (int i = 0; i < 4; i++) v.weight[i] = c.weight[i], v.bone[i] = c.bone[i];
    v.uv[0] = 0.25f;
    v.color = 7;
    return v;
}

ShadeState FurState() {
    ShadeState s{};
    s.shader_type = kFurShader;
    s.options = uint64_t(1) << shader_opt::kPseudoHdr | uint64_t(1) << shader_opt::kSpecular;
    auto ps = [&](int reg, float x, float y, float z, float w) {
        float* r = s.ps[ShadeRegIndex(reg)];
        r[0] = x, r[1] = y, r[2] = z, r[3] = w;
    };
    ps(0, 0.5f, 1, 1, 0.5f);
    ps(1, 0.2f, 0.4f, 0.6f, 1);
    ps(11, 2, -0.25f, 3, 0);
    ps(12, 0.5f, 0.25f, 1, 0.5f);
    s.vs[ShadeRegIndex(20)][0] = 1;
    s.vs[ShadeRegIndex(21)][1] = 1;
    return s;
}

}  // namespace

TEST_CASE("a fur shell's vertices are where the game's vertex shader puts them") {
    for (const FurCase& c : kFurCases) {
        std::vector<Vertex> v = {Vert(c)};
        DeformFur(Shell(c), v);
        for (int i = 0; i < 3; i++) CHECK(v[0].pos[i] == doctest::Approx(c.want[i]).epsilon(1e-4));
        CHECK(v[0].uv[0] == 0.25f);
        CHECK(v[0].color == 7);
    }
}

TEST_CASE("fur that doesn't lag or droop is its mesh moved out along its normals") {
    FurShell f;
    f.rows = {1, 0, 0, 10, 0, 1, 0, 20, 0, 0, 1, 30, 1, 0, 0, 10, 0, 1, 0, 20, 0, 0, 1, 30};
    f.lag[0] = f.lag[1] = 2;  // limits, with nothing to limit
    f.height = 0.5f;
    std::vector<Vertex> v(2);
    v[0].nrm[1] = 1;
    v[1].nrm[2] = 1;  // straight up: no way down the surface, so no NaN
    v[1].weight[0] = 1;
    DeformFur(f, v);
    CHECK(v[0].pos[0] == 10);
    CHECK(v[0].pos[1] == 20.5f);
    CHECK(v[0].pos[2] == 30);
    CHECK(v[1].pos[0] == 10);
    CHECK(v[1].pos[1] == 20);
    CHECK(v[1].pos[2] == 30.5f);
}

TEST_CASE("a fur shell is decoded from its mesh, which it leaves as it was") {
    const FurCase& c = kFurCases[0];
    auto mesh = std::make_shared<Geometry>();
    mesh->verts = {Vert(c), Vert(c), Vert(c)};
    mesh->indices = {0, 1, 2};
    Geometry shell;
    shell.deferred = std::make_shared<DeferredGeometry>();
    shell.deferred->fur = std::make_unique<FurShell>(Shell(c));
    shell.deferred->fur->source = mesh;
    DecodeDeferred(shell);
    REQUIRE(shell.verts.size() == 3);
    CHECK(shell.indices == mesh->indices);
    CHECK(shell.verts[2].pos[1] == doctest::Approx(c.want[1]).epsilon(1e-4));
    CHECK(mesh->verts[2].pos[1] == c.pos[1]);
    CHECK(shell.deferred->work.done());
    CHECK_FALSE(shell.deferred->fur);
}

TEST_CASE("a fur shell's colour is its light and texture, its hairs cut by s12") {
    ShadeState s = FurState();
    s.maps[kMapGlow] = std::make_shared<Texture>();
    DrawItem d{};
    d.rect_shader = -1;
    RasterOptions o;
    ShadeParams sp;
    PackShade(d, &s, o, true, sp);
    CHECK((sp.flags.x & kShadeFur) != 0);
    CHECK((sp.flags.x & kShadePerVertex) != 0);
    CHECK((sp.flags.x & kShadeGlow) != 0);
    // stale options its shaders don't have
    CHECK((sp.flags.x & (kShadePseudoHdr | kShadeSpecular)) == 0);

    // unlit but for the ambient: c0 c1
    const float p[3] = {0, 0, 0}, n[3] = {0, 0, 1}, vc[4] = {1, 1, 1, 1}, ao[2] = {1, 1};
    float diffuse[3], added[3];
    LightVertexCpu(sp, p, n, vc, ao, diffuse, added);
    CHECK(diffuse[0] == doctest::Approx(0.1f));
    CHECK(diffuse[1] == doctest::Approx(0.4f));

    const float texel[4] = {0.5f, 1, 1, 1}, none[4] = {1, 1, 1, 1}, hairs[4] = {1, 1, 1, 0.75f};
    float out[4];
    auto shade = [&](const float glow[4]) {
        ShadePixelCpu(sp, p, n, vc, texel, none, glow, none, 100, ao, diffuse, added, out,
                      nullptr, nullptr, 1, nullptr);
    };
    shade(hairs);
    CHECK(out[0] == doctest::Approx(0.5f * 0.1f * 0.5f));
    CHECK(out[1] == doctest::Approx(0.4f * 0.25f));
    CHECK(out[2] == doctest::Approx(0.6f));
    // sat(2 * .75 * (1 * 1 * .5) - .25) * .5
    CHECK(out[3] == doctest::Approx(0.25f));
    const float gap[4] = {1, 1, 1, 0.1f};
    shade(gap);
    CHECK(out[3] == 0);

    // s12 is read at its own scale; other draws' glow maps at the mesh's uv
    const float uv[2] = {0.25f, 0.5f};
    float at[2];
    GlowUvCpu(sp, uv, at);
    CHECK(at[0] == 0.75f);
    CHECK(at[1] == 1.5f);
    sp.flags.x &= ~kShadeFur;
    GlowUvCpu(sp, uv, at);
    CHECK(at[0] == 0.25f);
}
