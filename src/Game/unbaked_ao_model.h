#pragma once
// A mesh that asks for ambient occlusion but never had it baked (fix_unbaked_ao).
//
// RB3 keeps a character mesh's occlusion in its vertex colours, baked by the
// Milo tools' RndAmbientOcclusion: red the cosine-weighted visibility (0.886
// where nothing is in the way), green, blue and alpha its direction as
// spherical-harmonic linear terms (0.5 + 0.5 t). With RndMesh's
// has_ao_calculation set, the shader dims the ambient and the box lights by
// red, and point light 0 by the visibility toward it over a bare surface's
// (out/research/m2_shader_ucode.md 3):
//
//     vis   = 0.282095 R + 0.488603 ((2A-1) L.x + (2G-1) L.y + (2B-1) L.z)
//
// glTFMilo sets has_ao_calculation on every mesh whose material has a normal
// map and writes the vertex colours white. Then (2A-1, 2G-1, 2B-1) is (1, 1, 1)
// at every vertex, whichever way the surface faces, and vis goes negative for
// a light toward -x, -y or -z in the mesh's space: the key light goes out on
// that mesh, on a 360 too. Rock Band 3 Deluxe's custom characters are mostly
// glTFMilo's (129 of the 195 in its patch ark have such meshes, Fry's body and
// arms among them). A real bake can't come out white: red is at most 0.886, so
// a mesh whose every vertex colour is white has no occlusion to show, and
// leaving has_ao_calculation off lights it as a bare surface, as RB3 does its
// eyes (white, with has_ao_calculation off).
//
// Pure logic, tested in tests/unbaked_ao_test.cpp; the hook is RndMesh::Load
// in src/Hooks/graphics.cpp.

#include <cstddef>
#include <cstdint>

namespace band3::unbaked_ao {

// a channel this close to 1 is white: RB3 stores the colour as bytes (/255)
constexpr float kWhite = 254.5f / 255.0f;

// rgba: count vertices' colours, four floats each (RndMesh::Vert's colour).
// True when there's at least one vertex and every channel of every vertex is
// white.
inline bool IsUnbaked(const float* rgba, size_t count) {
    if (!rgba || count == 0) return false;
    for (size_t i = 0; i < count * 4; i++)
        if (!(rgba[i] >= kWhite)) return false;
    return true;
}

// The same for packed colours, a u32 a vertex (the Xbox compressed vertices'
// colour, which RndMesh::LoadVertices keeps as read: 36 bytes a vertex, the
// colour at +12): white is 0xFFFFFFFF in either byte order.
inline bool IsUnbakedPacked(const uint32_t* colours, size_t count) {
    if (!colours || count == 0) return false;
    for (size_t i = 0; i < count; i++)
        if (colours[i] != 0xFFFFFFFFu) return false;
    return true;
}

}  // namespace band3::unbaked_ao
