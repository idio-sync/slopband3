// A skinned mesh whose bone didn't resolve (an outfit naming a bone the
// character's skeleton hasn't got) has a null bone pointer, and
// DxMesh::SetTransforms reads the bone's transform through it: a crash in the
// closet or on stage. Such a mesh's transforms are skipped instead (it isn't
// skinned), and the mesh and its missing bones' places in its list are logged
// once. Classic garments (classic_clothes.cpp) met it first.

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>

extern "C" void __imp__DxMesh__SetTransforms(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__RndMesh__SetKeepMeshData(PPCContext& ctx, uint8_t* base);

namespace {

// RndMesh (rb3-xenon rndobj/Mesh.h; as src/Render/scene_capture.cpp reads it)
constexpr uint32_t kMesh_BonesBegin = 0x114;  // std::vector<RndBone>
constexpr uint32_t kMesh_BonesEnd = 0x118;
constexpr uint32_t kBone_Size = 76;           // ObjPtr<RndTransformable> (pointer at +8), Transform
constexpr uint32_t kBone_Trans = 8;
constexpr uint32_t kObject_Name = 0x18;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

std::string ReadName(uint8_t* base, uint32_t p) {
    std::string s;
    if (p < 0x10000) return s;
    for (uint32_t i = 0; i < 64; i++) {
        const char c = static_cast<char>(base[p + i]);
        if (!c) break;
        s.push_back(c);
    }
    return s;
}

// RndMesh's Hmx::Object is a virtual base: the vbtable at +4 holds its offset
std::string MeshName(uint8_t* base, uint32_t mesh) {
    const uint32_t table = Load32(base, mesh + 4);
    if (table < 0x82000000u || table >= 0x84000000u) return {};
    for (int k = 1; k <= 3; k++) {
        const int32_t off = static_cast<int32_t>(Load32(base, table + 4 * k));
        if (off <= 0 || off > 0x1000) continue;
        const std::string name = ReadName(base, Load32(base, mesh + 4 + static_cast<uint32_t>(off) + kObject_Name));
        if (!name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return c >= 0x20 && c < 0x7f; }))
            return name;
    }
    return {};
}

}  // namespace

// DxMesh::SetTransforms(DxMesh*): the bone transforms of a skinned mesh
extern "C" REX_FUNC(DxMesh__SetTransforms) {
    const uint32_t mesh = ctx.r3.u32;
    const uint32_t begin = mesh ? Load32(base, mesh + kMesh_BonesBegin) : 0;
    const uint32_t end = mesh ? Load32(base, mesh + kMesh_BonesEnd) : 0;
    if (begin && end > begin && (end - begin) % kBone_Size == 0 && (end - begin) / kBone_Size < 4096) {
        const uint32_t count = (end - begin) / kBone_Size;
        for (uint32_t i = 0; i < count; i++) {
            if (Load32(base, begin + i * kBone_Size + kBone_Trans)) continue;
            static std::mutex mutex;
            static std::set<uint32_t> logged;
            std::lock_guard lock(mutex);
            if (logged.insert(mesh).second) {
                std::string missing;
                for (uint32_t j = i; j < count; j++)
                    if (!Load32(base, begin + j * kBone_Size + kBone_Trans)) missing += (missing.empty() ? "" : ", ") + std::to_string(j);
                REXLOG_WARN("Mesh {} has no bone {} of its {} (a bone the skeleton hasn't got), so it isn't skinned",
                            MeshName(base, mesh), missing, count);
            }
            return;
        }
    }
    __imp__DxMesh__SetTransforms(ctx, base);
}

// RndMesh::SetKeepMeshData(RndMesh*, bool). BandCharacter::SyncObjects, out of
// the closet, empties the character's MeshDeform list (BandCharacter +0x684),
// calling deform->Mesh()->SetKeepMeshData(false) and deleting each deform, and
// never checks the mesh. A deform whose mesh is gone (its ObjPtr nulled) read
// guest 0x135 there (crash 2026-11-23, prefab_classic_vocals18 loading from the
// overshell character list). A null mesh is skipped instead; the deform is
// still deleted after. The caller is logged once.
extern "C" REX_FUNC(RndMesh__SetKeepMeshData) {
    if (!ctx.r3.u32) {
        static std::mutex mutex;
        static std::set<uint32_t> logged;
        std::lock_guard lock(mutex);
        if (logged.insert(static_cast<uint32_t>(ctx.lr)).second)
            REXLOG_WARN("RndMesh::SetKeepMeshData on no mesh (a MeshDeform whose mesh is gone), called from {:08X}; skipped",
                        static_cast<uint32_t>(ctx.lr));
        return;
    }
    __imp__RndMesh__SetKeepMeshData(ctx, base);
}
