#pragma once
// The head shape a whole-body character was bound at. BandCharacter::DeformHead
// shapes the face bones (BandHeadShaper: the eyes' and lids' pivots, the brows,
// the teeth) only for an outfit with a head.mesh, so a prefab that hides its
// head keeps whatever face its pooled BandCharacter last had: the skeleton's
// when fresh, else the last stock head's, either gender's. That is the Xbox
// 360's behaviour too, but the models were bound at one face: Rock Band 3
// Deluxe's women (Rumi, Mira, Zoey, D.Va, 2B, ...) at the female head shape,
// its men and a few women (Jinu, Alula, Ragatha, ...) at skeleton.milo's rest.
// On the wrong face their eyes sat about an inch off (out of the face, or
// sunk under the lids).
//
// A mesh's bind is in its bones' offset matrices (RndMesh's bone list: mesh
// space -> bone space at bind, row vectors, p' = p * m + v), so the eye's (or
// upper lid's) position in the head's frame at bind is the translation of
// inverse(offset eye) x offset head. Its nearest of the three faces below is
// the one the character gets (src/Hooks/custom_characters.cpp). Pure logic,
// tested in tests/head_shape_test.cpp; the reference values come from the
// game's char/main/gen/skeleton.milo, head_<gender>_clips.milo's "base" and
// viseme_<gender>.milo's Base (tools/ghcheck/rig.py, game_rest_worlds).

#include <array>
#include <cmath>
#include <optional>

namespace band3::head_shape {

enum class Shape { Skeleton, Male, Female };

inline const char* ShapeName(Shape s) {
    switch (s) {
        case Shape::Skeleton: return "skeleton rest";
        case Shape::Male: return "male head shape";
        case Shape::Female: return "female head shape";
    }
    return "?";
}

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

// a Transform: its rows (Hmx::Matrix3) and translation, p' = p * m + v
struct Xfm {
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 v;
};

// the bone the bind is measured at: the left eye (whose pivot the head shape
// moves), or the left upper lid for a model without eyeballs of its own
enum class Bone { Eye, Lid };

// position of `bone_offset`'s bone in `head_offset`'s bone's frame at bind:
// inverse(bone offset) x head offset, its translation
inline std::optional<Vec3> BindInHead(const Xfm& bone_offset, const Xfm& head_offset) {
    const auto& a = bone_offset.m;
    const float det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                      a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                      a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    if (!std::isfinite(det) || std::fabs(det) < 1e-6f) return std::nullopt;
    float inv[3][3];
    inv[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / det;
    inv[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / det;
    inv[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det;
    inv[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) / det;
    inv[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det;
    inv[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / det;
    inv[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / det;
    inv[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / det;
    inv[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det;
    // inverse(bone offset)'s translation: -v * inverse(m)
    const Vec3& v = bone_offset.v;
    const float iv[3] = {-(v.x * inv[0][0] + v.y * inv[1][0] + v.z * inv[2][0]),
                         -(v.x * inv[0][1] + v.y * inv[1][1] + v.z * inv[2][1]),
                         -(v.x * inv[0][2] + v.y * inv[1][2] + v.z * inv[2][2])};
    // then through the head offset: iv * head m + head v
    const auto& h = head_offset.m;
    return Vec3{iv[0] * h[0][0] + iv[1] * h[1][0] + iv[2] * h[2][0] + head_offset.v.x,
                iv[0] * h[0][1] + iv[1] * h[1][1] + iv[2] * h[2][1] + head_offset.v.y,
                iv[0] * h[0][2] + iv[1] * h[1][2] + iv[2] * h[2][2] + head_offset.v.z};
}

// where the bone stands in the head's frame on each face, as the game poses a
// character of that gender (the eye doesn't depend on it; the lid does, by the
// viseme Base the face servo applies)
inline Vec3 Expected(Bone bone, bool female, Shape shape) {
    static constexpr Vec3 kEye[3] = {
        {2.8231f, 3.0452f, 1.3778f}, {2.8169f, 3.5310f, 1.3886f}, {1.9043f, 3.4516f, 1.2696f}};
    static constexpr Vec3 kLidMale[3] = {
        {2.8231f, 3.0452f, 1.3778f}, {2.8169f, 3.5310f, 1.3886f}, {1.9044f, 3.4516f, 1.2696f}};
    static constexpr Vec3 kLidFemale[3] = {
        {2.9483f, 2.6698f, 1.5092f}, {2.9421f, 3.1556f, 1.5201f}, {2.0296f, 3.0763f, 1.4011f}};
    const int i = static_cast<int>(shape);
    if (bone == Bone::Eye) return kEye[i];
    return female ? kLidFemale[i] : kLidMale[i];
}

inline float Distance(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// further than this from all three faces, the bind isn't one of them (a face
// rigged some other way): the character is left as the game leaves it
constexpr float kMaxFit = 1.5f;

struct Fit {
    Shape shape;
    float distance;
};

inline std::optional<Fit> Nearest(Bone bone, bool female, const Vec3& bind) {
    if (!std::isfinite(bind.x) || !std::isfinite(bind.y) || !std::isfinite(bind.z)) return std::nullopt;
    Fit best{Shape::Skeleton, Distance(bind, Expected(bone, female, Shape::Skeleton))};
    for (Shape s : {Shape::Male, Shape::Female}) {
        const float d = Distance(bind, Expected(bone, female, s));
        if (d < best.distance) best = {s, d};
    }
    if (best.distance > kMaxFit) return std::nullopt;
    return best;
}

// skeleton.milo's local positions of the bones the head clips position (the
// 19 .pos channels of head_<gender>_clips.milo's "base"; its 9 rotations are
// the skeleton's to 0.05 degrees, so posing "base" first and these after gives
// the skeleton's face)
struct BonePos {
    const char* name;
    Vec3 pos;
};
inline constexpr std::array<BonePos, 19> kSkeletonFace = {{
    {"bone_L-brow2-eyeshape.mesh", {0.0f, 0.0f, 0.0f}},
    {"bone_L-brow3-eyeshape.mesh", {0.0f, 0.0f, 0.0f}},
    {"bone_L-eye-base.mesh", {2.8231f, 3.0452f, 1.3778f}},
    {"bone_L-eyelid-low-blink.mesh", {0.1577f, 0.0875f, 0.1773f}},
    {"bone_L-lid-blink.mesh", {1.2570f, -0.1086f, 0.1357f}},
    {"bone_R-brow2-eyeshape.mesh", {0.0f, 0.0f, 0.0f}},
    {"bone_R-brow3-eyeshape.mesh", {0.0f, 0.0f, 0.0f}},
    {"bone_R-eye-base.mesh", {2.8229f, 3.0433f, -1.3881f}},
    {"bone_R-eyelid-low-blink.mesh", {-0.0522f, 0.0877f, 0.1774f}},
    {"bone_R-lid-blink.mesh", {1.2696f, -0.1090f, -0.0228f}},
    {"bone_jaw_base.mesh", {0.0f, 0.0f, 0.0f}},
    {"bone_lowerteeth-base.mesh", {2.9118f, 0.9419f, -0.0006f}},
    {"bone_upperteeth-base.mesh", {0.2722f, 3.9607f, 0.0f}},
    {"exo_L-brow1.mesh", {0.0f, 0.0f, 0.0f}},
    {"exo_L-brow2.mesh", {0.0f, 0.0f, 0.0f}},
    {"exo_L-brow3.mesh", {0.0f, 0.0f, 0.0f}},
    {"exo_R-brow1.mesh", {0.0f, 0.0f, 0.0f}},
    {"exo_R-brow2.mesh", {0.0f, 0.0f, 0.0f}},
    {"exo_R-brow3.mesh", {0.0f, 0.0f, 0.0f}},
}};

}  // namespace band3::head_shape
