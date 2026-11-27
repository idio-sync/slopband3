#pragma once

// Inspecting the characters in a native view capture (replay.cpp's
// --dump-draws, --pose and --look): which skinned draw is which mesh, its
// bones and its skinning's health, a draw's bones replaced from a file, and a
// close-up camera in the venue's own light.
//
// The bone convention (DrawItem::bones, as scene_capture.cpp's CaptureMesh
// reads them, and what --dump-draws writes and --pose reads): one 4x4 matrix
// per entry of the mesh's own bone list (RndMesh::mBones, in the milo's
// order: a vertex's bone index k picks entry k), row vectors, p' = p * M, so
// the translation is the last row (m[3][0..2]) and the last column is
// 0,0,0,1. Each is the mesh's bind offset for that bone (the mesh space to
// the bone's space at bind, the milo's per-bone matrix) times the bone's
// world transform this frame: M = Offset * BoneWorld, the inverse bind
// already in. A vertex's world position is the sum over its four
// influences of weight * (pos * M[bone]) with pos the mesh-space position the
// mesh stores (Vertex::pos, the "rest" of --dump-draws); the fourth weight is
// 1 less the other three, as the game decodes it. In JSON a matrix is 16
// numbers row by row (m[0][0], m[0][1], ... m[3][3]) or four rows of four.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "src/Net/json.h"
#include "src/Render/camera_cut.h"
#include "src/Render/free_cam.h"
#include "src/Render/scene_capture.h"

namespace band3::render::inspect {

using Vec3 = std::array<float, 3>;

// a matrix from 16 numbers, or four rows of four
inline bool ParseMatrix(const json::Value& v, Mat4& m) {
    const auto& items = v.Items();
    if (items.size() == 16) {
        for (int i = 0; i < 16; i++) {
            if (!items[i].IsNumber()) return false;
            m.m[i / 4][i % 4] = float(items[i].Number());
        }
        return true;
    }
    if (items.size() != 4) return false;
    for (int r = 0; r < 4; r++) {
        const auto& row = items[r].Items();
        if (row.size() != 4) return false;
        for (int c = 0; c < 4; c++) {
            if (!row[c].IsNumber()) return false;
            m.m[r][c] = float(row[c].Number());
        }
    }
    return true;
}

inline bool SameBones(const std::vector<Mat4>& a, const std::vector<Mat4>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Mat4)) == 0);
}

struct PoseResult {
    std::string error;           // empty when it applied
    size_t draws_changed = 0;    // every draw given new bones, followers included
    size_t bones_changed = 0;    // matrices replaced, over the named draws
    std::set<uint32_t> meshes;   // the meshes posed
    size_t velocity_dropped = 0; // their motion blur object pass entries left out
};

// A pose file: {"draws": {"<draw>": <bones>, "mesh:<hex>": <bones>}} (or the
// object of draws alone), <bones> either the whole palette (an array of as
// many matrices as the draw has bones) or some of it ({"<bone>": matrix}).
// A draw named by its index gives its new bones to every draw of the same
// mesh that had the same bones (the mesh in the shadow map's pass, its later
// material passes), so its shadow follows; "mesh:<hex>" poses every draw of
// that mesh. The motion blur's object pass entries of a posed mesh are left
// out (its velocity is the camera's alone), as their palettes are the old
// pose's.
inline PoseResult ApplyPose(FrameCapture& fc, std::string_view text) {
    PoseResult res;
    const std::optional<json::Value> doc = json::Parse(text);
    if (!doc || !doc->IsObject()) {
        res.error = "the pose file isn't a JSON object";
        return res;
    }
    const json::Value& draws = (*doc)["draws"].IsObject() ? (*doc)["draws"] : *doc;
    std::vector<bool> changed(fc.draws.size());
    // the palette `bones` gives a draw that has `old`
    auto palette = [&](const std::vector<Mat4>& old, const json::Value& bones, const std::string& key,
                       std::vector<Mat4>& out) -> bool {
        out = old;
        if (bones.IsArray()) {
            if (bones.Items().size() != old.size()) {
                res.error = key + ": " + std::to_string(bones.Items().size()) +
                            " matrices for a draw with " + std::to_string(old.size()) + " bones";
                return false;
            }
            for (size_t b = 0; b < old.size(); b++) {
                if (!ParseMatrix(bones.Items()[b], out[b])) {
                    res.error = key + ": bone " + std::to_string(b) + " isn't a matrix";
                    return false;
                }
            }
            return true;
        }
        if (!bones.IsObject()) {
            res.error = key + ": wants an array of matrices or an object of bone: matrix";
            return false;
        }
        for (const auto& [name, m] : bones.Members()) {
            char* end = nullptr;
            const long b = std::strtol(name.c_str(), &end, 10);
            if (!end || *end || b < 0 || size_t(b) >= old.size()) {
                res.error = key + ": no bone " + name + " (it has " + std::to_string(old.size()) + ")";
                return false;
            }
            if (!ParseMatrix(m, out[size_t(b)])) {
                res.error = key + ": bone " + name + " isn't a matrix";
                return false;
            }
        }
        return true;
    };
    for (const auto& [key, bones] : draws.Members()) {
        const size_t named = bones.IsArray() ? bones.Items().size() : bones.Members().size();
        if (key.rfind("mesh:", 0) == 0) {
            const uint32_t mesh = uint32_t(std::strtoul(key.c_str() + 5, nullptr, 16));
            bool any = false;
            for (size_t i = 0; i < fc.draws.size(); i++) {
                DrawItem& d = fc.draws[i];
                if (d.mesh != mesh || d.bones.empty()) continue;
                std::vector<Mat4> next;
                if (!palette(d.bones, bones, key, next)) return res;
                d.bones = std::move(next);
                changed[i] = true;
                any = true;
            }
            if (!any) {
                res.error = key + ": no skinned draw of that mesh";
                return res;
            }
            res.bones_changed += named;
            res.meshes.insert(mesh);
            continue;
        }
        char* end = nullptr;
        const long idx = std::strtol(key.c_str(), &end, 10);
        if (!end || *end || idx < 0 || size_t(idx) >= fc.draws.size()) {
            res.error = "no draw " + key + " (the capture has " + std::to_string(fc.draws.size()) + ")";
            return res;
        }
        const std::vector<Mat4> old = fc.draws[size_t(idx)].bones;
        if (old.empty()) {
            res.error = "draw " + key + " isn't skinned";
            return res;
        }
        std::vector<Mat4> next;
        if (!palette(old, bones, key, next)) return res;
        const uint32_t mesh = fc.draws[size_t(idx)].mesh;
        for (size_t i = 0; i < fc.draws.size(); i++) {
            DrawItem& d = fc.draws[i];
            if (i != size_t(idx) && (d.mesh != mesh || !SameBones(d.bones, old))) continue;
            d.bones = next;
            changed[i] = true;
        }
        res.bones_changed += named;
        res.meshes.insert(mesh);
    }
    res.draws_changed = size_t(std::count(changed.begin(), changed.end(), true));
    const size_t before = fc.velocity_objects.size();
    std::erase_if(fc.velocity_objects,
                  [&](const VelocityObject& v) { return res.meshes.contains(v.mesh); });
    res.velocity_dropped = before - fc.velocity_objects.size();
    return res;
}

// a draw's vertices where its bones (or its world) put them
inline std::vector<Vec3> WorldPositions(const DrawItem& d) {
    std::vector<Vec3> out;
    if (!d.geom) return out;
    out.resize(d.geom->verts.size());
    for (size_t i = 0; i < out.size(); i++) freecam::WorldPos(d, d.geom->verts[i], out[i].data());
    return out;
}

inline int DominantBone(const Vertex& v) {
    int best = -1;
    float w = 0;
    for (int k = 0; k < 4; k++) {
        if (v.weight[k] > w) {
            w = v.weight[k];
            best = v.bone[k];
        }
    }
    return best;
}

// The skinning's health: the weights' sums, and how far each edge of the
// mesh is stretched against its rest length (the mesh's own positions),
// relative to the median edge (so a scaled character reads 1): a vertex
// pulled away by a bad bone or weight leaves long thin spikes, edges many
// times their length.
struct SkinCheck {
    float weight_sum_min = 0, weight_sum_max = 0;
    size_t weights_off = 0;  // vertices whose weights sum more than 0.02 from 1
    size_t edges = 0;
    float scale = 0;           // the median world/rest length ratio
    float stretch_p99 = 0, stretch_max = 0;
    size_t over2 = 0, over3 = 0;  // edges stretched past 2x, 3x
    struct Edge {
        uint32_t a = 0, b = 0;
        float stretch = 0;
        Vec3 mid{};
        int bone_a = -1, bone_b = -1;  // their vertices' dominant bones
    };
    std::vector<Edge> worst;  // the most stretched, at most 8
};

inline SkinCheck CheckSkin(const DrawItem& d, const std::vector<Vec3>& world) {
    SkinCheck c;
    if (!d.geom || d.geom->verts.empty()) return c;
    const auto& verts = d.geom->verts;
    c.weight_sum_min = 1e30f;
    c.weight_sum_max = -1e30f;
    for (const Vertex& v : verts) {
        float s = 0;
        for (int k = 0; k < 4; k++) s += std::max(0.0f, v.weight[k]);
        c.weight_sum_min = std::min(c.weight_sum_min, s);
        c.weight_sum_max = std::max(c.weight_sum_max, s);
        if (std::fabs(s - 1) > 0.02f) c.weights_off++;
    }
    std::unordered_set<uint64_t> seen;
    struct Ratio {
        float r;
        uint32_t a, b;
    };
    std::vector<Ratio> ratios;
    const auto& ix = d.geom->indices;
    for (size_t t = 0; t + 2 < ix.size(); t += 3) {
        for (int e = 0; e < 3; e++) {
            uint32_t a = ix[t + e], b = ix[t + (e + 1) % 3];
            if (a == b || a >= verts.size() || b >= verts.size()) continue;
            if (a > b) std::swap(a, b);
            if (!seen.insert(uint64_t(a) << 32 | b).second) continue;
            float rest = 0, now = 0;
            for (int k = 0; k < 3; k++) {
                const float dr = verts[a].pos[k] - verts[b].pos[k];
                const float dw = world[a][k] - world[b][k];
                rest += dr * dr;
                now += dw * dw;
            }
            if (rest < 1e-10f) continue;
            ratios.push_back({std::sqrt(now / rest), a, b});
        }
    }
    c.edges = ratios.size();
    if (ratios.empty()) return c;
    std::vector<float> rs(ratios.size());
    for (size_t i = 0; i < ratios.size(); i++) rs[i] = ratios[i].r;
    std::nth_element(rs.begin(), rs.begin() + rs.size() / 2, rs.end());
    c.scale = rs[rs.size() / 2];
    if (!(c.scale > 0)) return c;
    for (Ratio& r : ratios) r.r /= c.scale;
    std::sort(ratios.begin(), ratios.end(), [](const Ratio& x, const Ratio& y) { return x.r > y.r; });
    c.stretch_max = ratios.front().r;
    c.stretch_p99 = ratios[std::min(ratios.size() - 1, ratios.size() / 100)].r;
    for (const Ratio& r : ratios) {
        if (r.r > 2) c.over2++;
        if (r.r > 3) c.over3++;
    }
    for (size_t i = 0; i < ratios.size() && i < 8; i++) {
        SkinCheck::Edge e;
        e.a = ratios[i].a;
        e.b = ratios[i].b;
        e.stretch = ratios[i].r;
        for (int k = 0; k < 3; k++) e.mid[k] = (world[e.a][k] + world[e.b][k]) / 2;
        e.bone_a = DominantBone(verts[e.a]);
        e.bone_b = DominantBone(verts[e.b]);
        c.worst.push_back(e);
    }
    return c;
}

// --- the close-up camera ---

struct Look {
    bool ok = false;
    std::string error;
    uint32_t cam = 0;  // the world camera moved
    Vec3 eye{}, at{};
    float hfov = 0, vfov = 0;  // degrees, as drawn
    int moved = 0, emptied = 0;
};

// The world camera (camera_cut.h's WorldCameraOf: the back buffer's camera
// with the most world draws) moved to `eye` looking at `at`, world +z up,
// `hfov_deg` degrees across (0: the game camera's) and its height from the
// picture's aspect (width / height), so a square picture isn't stretched.
// Every draw drawn through the world camera's view-projection moves with it
// (the spotlights' and soft particles' passes too) and the shades' eye; the
// back buffer's other cameras' draws (the track, the HUD) are left out.
inline Look ApplyLook(FrameCapture& fc, const float eye[3], const float at[3], float hfov_deg,
                      float aspect) {
    Look l;
    const WorldCamera wc = WorldCameraOf(fc);
    freecam::Pose pose{};
    Mat4 proj{};
    if (!wc.valid || !freecam::Decompose(wc.view_proj, pose, proj)) {
        l.error = "no perspective world camera";
        return l;
    }
    float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    if (!(freecam::Len3(d) > 0) || std::fabs(d[2]) >= freecam::Len3(d) * 0.9999f) {
        l.error = "eye and target must differ, and not straight up or down";
        return l;
    }
    // x scale: the field of view's; y: the x scale times the aspect
    const float sx = hfov_deg > 0 ? 1 / std::tan(hfov_deg / 2 / 57.29578f) : proj.m[0][0];
    for (int r = 0; r < 4; r++) proj.m[r][0] *= sx / proj.m[0][0];
    const float sy = proj.m[2][1];
    if (aspect > 0 && sy != 0)
        for (int r = 0; r < 4; r++) proj.m[r][1] *= sx * aspect / sy;
    const Mat4 vp = freecam::Mul(freecam::View(freecam::LookAt(eye, at)), proj);
    const Mat4 old_vp = wc.view_proj;
    auto empty = std::make_shared<Geometry>();
    std::vector<bool> moved_shade(fc.shades.size());
    for (DrawItem& it : fc.draws) {
        if (std::memcmp(&it.view_proj, &old_vp, sizeof(Mat4)) == 0) {
            it.view_proj = vp;
            if (it.shade >= 0 && size_t(it.shade) < moved_shade.size()) moved_shade[it.shade] = true;
            l.moved++;
        } else if (DrawnToBackBuffer(it) && it.cam != wc.cam && it.rect_shader < 0) {
            it.geom = empty;
            l.emptied++;
        }
    }
    for (size_t s = 0; s < fc.shades.size(); s++)
        if (moved_shade[s])
            for (int c = 0; c < 3; c++) fc.shades[s].eye[c] = eye[c];
    l.ok = true;
    l.cam = wc.cam;
    for (int c = 0; c < 3; c++) {
        l.eye[c] = eye[c];
        l.at[c] = at[c];
    }
    l.hfov = 2 * std::atan(1 / proj.m[0][0]) * 57.29578f;
    l.vfov = 2 * std::atan(1 / proj.m[2][1]) * 57.29578f;
    return l;
}

// Where to stand to frame a draw (or the vertices its bone leads, the
// largest weight): its centroid, from `dir` (target to eye; null: from the
// world camera, as the game sees it), at `dist` (0: so the vertices' radius
// fills the narrower field of view, 15% spare). False if there's nothing to
// frame.
inline bool FrameDraw(const FrameCapture& fc, size_t draw, long bone, const float* dir, float dist,
                      float hfov_deg, float aspect, float eye[3], float at[3], std::string& error) {
    if (draw >= fc.draws.size() || !fc.draws[draw].geom) {
        error = "no draw " + std::to_string(draw);
        return false;
    }
    const DrawItem& d = fc.draws[draw];
    const std::vector<Vec3> world = WorldPositions(d);
    double sum[3] = {};
    size_t n = 0;
    std::vector<size_t> picked;
    for (size_t i = 0; i < world.size(); i++) {
        if (bone >= 0 && DominantBone(d.geom->verts[i]) != bone) continue;
        picked.push_back(i);
        for (int c = 0; c < 3; c++) sum[c] += world[i][c];
        n++;
    }
    if (!n) {
        error = bone >= 0 ? "no vertex of draw " + std::to_string(draw) + " follows bone " +
                                std::to_string(bone) + " most"
                          : "draw " + std::to_string(draw) + " has no vertices";
        return false;
    }
    for (int c = 0; c < 3; c++) at[c] = float(sum[c] / double(n));
    float radius = 0;
    for (size_t i : picked) {
        float dd[3] = {world[i][0] - at[0], world[i][1] - at[1], world[i][2] - at[2]};
        radius = std::max(radius, freecam::Len3(dd));
    }
    float back[3];
    if (dir) {
        for (int c = 0; c < 3; c++) back[c] = dir[c];
    } else {
        const WorldCamera wc = WorldCameraOf(fc);
        freecam::Pose pose{};
        Mat4 proj{};
        if (!wc.valid || !freecam::Decompose(wc.view_proj, pose, proj)) {
            error = "no perspective world camera to look from";
            return false;
        }
        for (int c = 0; c < 3; c++) back[c] = pose.eye[c] - at[c];
    }
    const float bl = freecam::Len3(back);
    if (!(bl > 0)) {
        error = "no direction to look from";
        return false;
    }
    if (!(dist > 0)) {
        float h = hfov_deg > 0 ? hfov_deg : 30.0f;
        float half = std::tan(h / 2 / 57.29578f);
        if (aspect > 0 && aspect < 1) half *= aspect;  // narrower up and down when it's taller
        dist = std::max(radius, 0.01f) / half * 1.15f;
    }
    for (int c = 0; c < 3; c++) eye[c] = at[c] + back[c] / bl * dist;
    return true;
}

// --- --dump-draws ---

// nine digits: a float read back from them is the same float, so a pose made
// of the matrices written draws exactly the same picture
inline void PutMat(std::FILE* f, const Mat4& m) {
    std::fputc('[', f);
    for (int i = 0; i < 16; i++) std::fprintf(f, i ? ",%.9g" : "%.9g", double(m.m[i / 4][i % 4]));
    std::fputc(']', f);
}

inline void PutVec(std::FILE* f, const float* v, int n) {
    std::fputc('[', f);
    for (int i = 0; i < n; i++) std::fprintf(f, i ? ",%.6g" : "%.6g", double(v[i]));
    std::fputc(']', f);
}

// Every skinned draw of the capture as JSON (the header comment's convention
// for "bone_matrices"), with what's needed to tell which mesh it is (its
// address, vertex and triangle counts, its rest positions, uvs and bone
// influences) and CheckSkin's findings. `verts` false leaves the per-vertex
// arrays out. Returns the draws written.
inline size_t WriteDrawsJson(std::FILE* f, const FrameCapture& fc, const std::string& capture,
                             bool verts) {
    std::map<uint32_t, const MeshOwner*> owners;
    for (const MeshOwner& o : fc.mesh_owners) owners[o.mesh] = &o;
    std::map<uint32_t, std::vector<size_t>> by_mesh;
    for (size_t i = 0; i < fc.draws.size(); i++)
        if (!fc.draws[i].bones.empty()) by_mesh[fc.draws[i].mesh].push_back(i);
    std::string esc;
    for (char ch : capture) {
        if (ch == '\\' || ch == '"') esc += '\\';
        esc += ch;
    }
    std::fprintf(f, "{\"capture\":\"%s\",\"frame\":%llu,\"convention\":\"bone_matrices: per mesh bone "
                    "(the mesh's bone list order), row vectors p'=p*M, 16 numbers row by row, "
                    "translation in 12..14; M = bind offset (mesh space to bone space) * bone world "
                    "this frame; world = sum of weight * rest * M[bone]\"",
                 esc.c_str(), (unsigned long long)fc.frame);
    const WorldCamera wc = WorldCameraOf(fc);
    freecam::Pose pose{};
    Mat4 proj{};
    if (wc.valid && freecam::Decompose(wc.view_proj, pose, proj)) {
        std::fprintf(f, ",\"camera\":{\"cam\":\"0x%08X\",\"eye\":", wc.cam);
        PutVec(f, pose.eye, 3);
        std::fprintf(f, ",\"fwd\":");
        PutVec(f, pose.fwd, 3);
        std::fprintf(f, ",\"up\":");
        PutVec(f, pose.up, 3);
        std::fprintf(f, ",\"right\":");
        PutVec(f, pose.right, 3);
        std::fprintf(f, ",\"hfov\":%.4g,\"vfov\":%.4g,\"view_proj\":",
                     2 * std::atan(1 / proj.m[0][0]) * 57.29578, 2 * std::atan(1 / proj.m[2][1]) * 57.29578);
        PutMat(f, wc.view_proj);
        std::fputc('}', f);
    }
    std::fprintf(f, ",\"draws\":[");
    size_t written = 0;
    for (size_t i = 0; i < fc.draws.size(); i++) {
        const DrawItem& d = fc.draws[i];
        if (d.bones.empty() || !d.geom || d.geom->verts.empty()) continue;
        const std::vector<Vec3> world = WorldPositions(d);
        const SkinCheck sc = CheckSkin(d, world);
        float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        int front = 0;
        for (const Vec3& p : world) {
            for (int c = 0; c < 3; c++) {
                mn[c] = std::min(mn[c], p[c]);
                mx[c] = std::max(mx[c], p[c]);
            }
            float clip[4];
            freecam::Transform(p.data(), d.view_proj, clip);
            if (clip[3] > 0) {
                front++;
                for (int k = 0; k < 2; k++) {
                    lo[k] = std::min(lo[k], clip[k] / clip[3]);
                    hi[k] = std::max(hi[k], clip[k] / clip[3]);
                }
            }
        }
        std::fprintf(f, "%s\n{\"index\":%zu,\"mesh\":\"0x%08X\",\"cam\":\"0x%08X\",\"target\":\"0x%08X\","
                        "\"back_buffer\":%s,\"draw_mode\":%u,\"verts\":%zu,\"tris\":%zu,\"bones\":%zu",
                     written ? "," : "", i, d.mesh, d.cam, d.target, DrawnToBackBuffer(d) ? "true" : "false",
                     unsigned(d.draw_mode), d.geom->verts.size(), d.geom->indices.size() / 3,
                     d.bones.size());
        const auto own = owners.find(d.mesh);
        if (own != owners.end())
            std::fprintf(f, ",\"owner\":\"0x%08X\",\"owner_kind\":\"%s\"", own->second->owner,
                         own->second->kind == kOwnerBand    ? "band"
                         : own->second->kind == kOwnerCrowd ? "crowd"
                                                            : "other");
        std::fprintf(f, ",\"same_mesh\":[");
        bool first = true;
        for (size_t j : by_mesh[d.mesh]) {
            if (j == i) continue;
            std::fprintf(f, first ? "%zu" : ",%zu", j);
            first = false;
        }
        std::fprintf(f, "],\"blend\":%d,\"tex\":[%u,%u],\"world_min\":", d.blend, d.tex ? d.tex->width : 0,
                     d.tex ? d.tex->height : 0);
        PutVec(f, mn, 3);
        std::fprintf(f, ",\"world_max\":");
        PutVec(f, mx, 3);
        std::fprintf(f, ",\"in_front\":%d", front);
        if (front) {
            std::fprintf(f, ",\"ndc_min\":");
            PutVec(f, lo, 2);
            std::fprintf(f, ",\"ndc_max\":");
            PutVec(f, hi, 2);
        }
        std::fprintf(f, ",\"checks\":{\"weight_sum_min\":%.4g,\"weight_sum_max\":%.4g,\"weights_off\":%zu,"
                        "\"edges\":%zu,\"scale\":%.5g,\"stretch_p99\":%.4g,\"stretch_max\":%.4g,"
                        "\"edges_over_2x\":%zu,\"edges_over_3x\":%zu,\"worst\":[",
                     sc.weight_sum_min, sc.weight_sum_max, sc.weights_off, sc.edges, sc.scale,
                     sc.stretch_p99, sc.stretch_max, sc.over2, sc.over3);
        for (size_t k = 0; k < sc.worst.size(); k++) {
            const SkinCheck::Edge& e = sc.worst[k];
            std::fprintf(f, "%s{\"verts\":[%u,%u],\"stretch\":%.4g,\"bones\":[%d,%d],\"at\":", k ? "," : "",
                         e.a, e.b, e.stretch, e.bone_a, e.bone_b);
            PutVec(f, e.mid.data(), 3);
            std::fputc('}', f);
        }
        std::fprintf(f, "]},\"bone_matrices\":[");
        for (size_t b = 0; b < d.bones.size(); b++) {
            if (b) std::fputc(',', f);
            PutMat(f, d.bones[b]);
        }
        // each bone's vertices (those it leads) in the world: their centroid
        // and count, null for a bone that leads none
        std::vector<std::array<double, 4>> cen(d.bones.size());
        for (size_t v = 0; v < world.size(); v++) {
            const int b = DominantBone(d.geom->verts[v]);
            if (b < 0 || size_t(b) >= cen.size()) continue;
            for (int c = 0; c < 3; c++) cen[size_t(b)][c] += world[v][c];
            cen[size_t(b)][3] += 1;
        }
        std::fprintf(f, "],\"bone_centroids\":[");
        for (size_t b = 0; b < cen.size(); b++) {
            if (b) std::fputc(',', f);
            if (cen[b][3] == 0) {
                std::fprintf(f, "null");
                continue;
            }
            const float p[4] = {float(cen[b][0] / cen[b][3]), float(cen[b][1] / cen[b][3]),
                                float(cen[b][2] / cen[b][3]), float(cen[b][3])};
            PutVec(f, p, 4);
        }
        std::fputc(']', f);
        if (verts) {
            const auto& vs = d.geom->verts;
            std::fprintf(f, ",\"rest\":[");
            for (size_t v = 0; v < vs.size(); v++) {
                if (v) std::fputc(',', f);
                PutVec(f, vs[v].pos, 3);
            }
            std::fprintf(f, "],\"uv\":[");
            for (size_t v = 0; v < vs.size(); v++) {
                if (v) std::fputc(',', f);
                PutVec(f, vs[v].uv, 2);
            }
            // bone indices then weights, 8 a vertex
            std::fprintf(f, "],\"influences\":[");
            for (size_t v = 0; v < vs.size(); v++) {
                std::fprintf(f, "%s[%u,%u,%u,%u,%.4g,%.4g,%.4g,%.4g]", v ? "," : "", vs[v].bone[0],
                             vs[v].bone[1], vs[v].bone[2], vs[v].bone[3], vs[v].weight[0], vs[v].weight[1],
                             vs[v].weight[2], vs[v].weight[3]);
            }
            std::fprintf(f, "],\"world\":[");
            for (size_t v = 0; v < world.size(); v++) {
                if (v) std::fputc(',', f);
                PutVec(f, world[v].data(), 3);
            }
            std::fputc(']', f);
        }
        std::fputc('}', f);
        written++;
    }
    std::fprintf(f, "]}\n");
    return written;
}

}  // namespace band3::render::inspect
