#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include "src/game_writes.h"
#include "src/Hooks/loose_name.h"
#include "src/Hooks/milo_scene_paths.h"

// RB3Enhanced's Milo scene mods (source/MiloSceneHooks.c), ported. Addresses
// are RB3E's Xbox 360 TU5 ones (include/ports_xbox360.h), which match this
// project's function map; layouts are its include/rb3 headers', checked
// against the generated code and the xex's vtables. See docs/integrations.md.

extern "C" void __imp__op_shr_824186F0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BinStream__ReadVector3(PPCContext& ctx, uint8_t* base);
REX_EXTERN(BinStream__ReadEndian);
REX_EXTERN(operator_new);
REX_EXTERN(FileStream____ct);

namespace {

// RndMesh::gRev: the revision of the mesh being read
constexpr uint32_t kRndMesh_gRev = 0x82CC2638;

// Hmx::Object
constexpr uint32_t kObject_Name = 0x18;     // const char*
constexpr uint32_t kObject_PreLoad = 18;    // vtable: void (Object*, BinStream&)
constexpr uint32_t kObject_PostLoad = 19;   // vtable: void (Object*, BinStream&)

// DirLoader
constexpr uint32_t kDirLoader_Stream = 56;  // BinStream*, the scene's
constexpr uint32_t kDirLoader_Rev = 60;     // the scene's revision; over 1, objects end in ADDEADDE

// BinStream's vtable (FileStream's at 0x821186FC)
constexpr uint32_t kBinStream_DeletingDtor = 0;  // (BinStream*, int flags), 1 frees it
constexpr uint32_t kBinStream_Name = 5;          // const char* (BinStream*)
constexpr uint32_t kBinStream_ReadImpl = 8;      // void (BinStream*, void*, int)
constexpr uint32_t kBinStream_SeekImpl = 10;     // void (BinStream*, int offset, SeekType)

// FileStream(FileStream*, const char* path, FileType, bool little_endian)
constexpr uint32_t kFileStream_Size = 40;
constexpr uint32_t kBinStream_LittleEndian = 4;  // bool
constexpr uint32_t kFileStream_Fail = 28;        // bool, set when the file didn't open
constexpr uint32_t kFileTypeArk = 0;             // through NewFile, so loose files too

thread_local bool t_reading_vert = false;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : nullptr;
}

// context for calling a guest function from a hook: a stack below the
// caller's frame, with its r13 (as band3::Symbol does)
PPCContext CallContext(uint32_t r1, const PPCRegister& r13, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = r1 - reserve;
    call.r13 = r13;
    return call;
}

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    return CallContext(ctx.r1.u32, ctx.r13, reserve);
}

// calls the object's virtual method `slot`; the arguments after `this` are set in `call`
void CallVirtual(PPCContext& call, uint8_t* base, uint32_t object, uint32_t slot) {
    const uint32_t method = Load32(base, Load32(base, object) + slot * 4);
    call.r3.u64 = object;
    rex::ppc::ResolveFunction(method)(call, base);
}

uint8_t* GuestBase() {
    return band3::sdk::Membase();
}

// A scene object being read from a loose file: its PreLoad has read from the
// file, and its PostLoad reads from it too. Keyed by the DirLoader, which loads
// one object at a time but may leave between the two for a later frame.
struct LooseObject {
    uint32_t object = 0;
    uint32_t stream = 0;  // FileStream*
};
std::mutex g_mutex;
std::unordered_map<uint32_t, LooseObject> g_loose_objects;

void FreeStream(uint32_t r1, const PPCRegister& r13, uint8_t* base, uint32_t stream) {
    PPCContext call = CallContext(r1, r13, 0x400);
    call.r4.u64 = 1;
    CallVirtual(call, base, stream, kBinStream_DeletingDtor);
}

// A FileStream reading path, or 0 if it doesn't open. Its byte order is the
// file's: RB3E takes a first word over 100 (a revision, read big-endian) for a
// little-endian file, which Guitar Hero 2 and older saved.
uint32_t OpenObjectFile(uint32_t r1, const PPCRegister& r13, uint8_t* base, const std::string& path) {
    PPCContext call = CallContext(r1, r13, 0x400);
    call.r3.u64 = kFileStream_Size;
    operator_new(call, base);
    const uint32_t stream = call.r3.u32;
    if (!stream) return 0;

    // the path below this frame, the calls' stack below that
    const uint32_t guest_path = r1 - 0x300;
    std::memcpy(base + guest_path, path.c_str(), path.size() + 1);
    call = CallContext(r1, r13, 0x400);
    call.r3.u64 = stream;
    call.r4.u64 = guest_path;
    call.r5.u64 = kFileTypeArk;
    call.r6.u64 = 0;
    FileStream____ct(call, base);
    if (base[stream + kFileStream_Fail]) {
        FreeStream(r1, r13, base, stream);
        return 0;
    }

    const uint32_t first_word = r1 - 0x1F0;
    std::memset(base + first_word, 0, 4);
    call = CallContext(r1, r13, 0x400);
    call.r4.u64 = first_word;
    call.r5.u64 = 4;
    CallVirtual(call, base, stream, kBinStream_ReadImpl);
    base[stream + kBinStream_LittleEndian] = Load32(base, first_word) > 100 ? 1 : 0;
    call = CallContext(r1, r13, 0x400);
    call.r4.u64 = 0;
    call.r5.u64 = 0;  // kSeekBegin
    CallVirtual(call, base, stream, kBinStream_SeekImpl);
    return stream;
}

}  // namespace

// operator>>(BinStream&, RndMesh::Vert&): one vertex of a mesh. At revision 34
// it reads the position and the normal as three floats each, but the meshes
// Guitar Hero II (360), Rock Band 1 and Rock Band 2 saved at that revision
// have four (x, y, z, w), so each vertex after the first is read 4 bytes off
// and the mesh comes out torn. RB3E reads and drops the fourth float of both,
// as this does.
extern "C" REX_FUNC(op_shr_824186F0) {
    t_reading_vert = true;
    __imp__op_shr_824186F0(ctx, base);
    t_reading_vert = false;
}

// BinStream::ReadVector3(BinStream*, Vector3*), returning the stream
extern "C" REX_FUNC(BinStream__ReadVector3) {
    const uint32_t stream = ctx.r3.u32;
    __imp__BinStream__ReadVector3(ctx, base);
    if (!t_reading_vert || *rex::memory::GuestPtr<rex::BE<int32_t>*>(base, kRndMesh_gRev) != 34) {
        return;
    }
    // BinStream::ReadEndian(BinStream*, void* out, int size) into scratch
    // below this call's frame
    PPCContext call = CallContext(ctx, 0x100);
    call.r3.u64 = stream;
    call.r4.u64 = ctx.r1.u32 - 0x20;
    call.r5.u64 = 4;
    BinStream__ReadEndian(call, base);
    ctx.r3.u64 = stream;
}

// DirLoader::LoadObjs, about to call object->PreLoad(*scene_stream)
// (band3_midasm_hooks.toml). With a loose file at the object's
// SceneObjectPath, the object reads from that instead, as RB3E's LoadObj
// does: one mesh, texture or material of a scene replaced without rebuilding
// the scene. Unlike RB3E, its PostLoad reads from the file too (below): some
// objects read part of their data there. The scene's own copy of the object is
// then skipped by the ReadDead after PostLoad, which reads on to the ADDEADDE
// that ends it. True when the object was read here.
bool MiloScenePreLoadHook(PPCRegister& r13, PPCRegister& r29, PPCRegister& r30) {
    // r1 from the hooked function's context: rexglue v0.11 passes no r1 to a mid-function
    // hook; it's the hooked function's own context's (the bound one may be band3's, in a call it made)
    const PPCRegister& r1 = band3::sdk::ContextOf(r13).r1;
    uint8_t* base = GuestBase();
    const uint32_t object = r29.u32;
    const uint32_t loader = r30.u32;

    {
        // one left by a loader that went away before its PostLoad
        std::lock_guard lock(g_mutex);
        if (auto it = g_loose_objects.find(loader); it != g_loose_objects.end()) {
            FreeStream(r1.u32, r13, base, it->second.stream);
            g_loose_objects.erase(it);
        }
    }
    const char* name = GuestStr(base, Load32(base, object + kObject_Name));
    if (!name || !*name) return false;
    const uint32_t scene_stream = Load32(base, loader + kDirLoader_Stream);
    PPCContext call = CallContext(r1.u32, r13, 0x400);
    CallVirtual(call, base, scene_stream, kBinStream_Name);
    const char* scene = GuestStr(base, call.r3.u32);
    if (!scene) return false;
    const int32_t rev = static_cast<int32_t>(Load32(base, loader + kDirLoader_Rev));
    const std::string path = band3::SceneObjectPath(scene, name);
    {
        // where each scene's objects are looked for, once, for modders
        static std::mutex logged_mutex;
        static std::set<std::string> logged;
        std::lock_guard lock(logged_mutex);
        if (logged.insert(scene).second) {
            REXLOG_DEBUG("Scene objects: {} (rev {}) from {}", scene, rev,
                         path.empty() ? std::string("(none)") : path.substr(0, path.rfind('/') + 1));
        }
    }
    // without the ADDEADDE, the scene's own copy couldn't be skipped
    if (rev <= 1 || path.empty()) return false;
    const std::string loose = band3::LooseName(path);
    if (!band3::GameFileExists(loose)) return false;
    if (loose.size() > band3::kMaxLooseName) {
        REXLOG_WARN("Scene object: {} is in the game folder, but its path is over {} characters, "
                    "so the scene's {} is read",
                    loose, band3::kMaxLooseName, name);
        return false;
    }

    const uint32_t stream = OpenObjectFile(r1.u32, r13, base, path);
    if (!stream) {
        REXLOG_WARN("Scene object: couldn't open {}, so the scene's {} is read", loose, name);
        return false;
    }
    REXLOG_INFO("Scene object: {} in {} from {}{}", name, scene, loose,
                base[stream + kBinStream_LittleEndian] ? " (little-endian)" : "");

    call = CallContext(r1.u32, r13, 0x400);
    call.r4.u64 = stream;
    CallVirtual(call, base, object, kObject_PreLoad);

    std::lock_guard lock(g_mutex);
    g_loose_objects[loader] = {object, stream};
    return true;
}

// DirLoader::LoadObjs, about to call object->PostLoad(*scene_stream): an
// object read from a loose file finishes reading from it, and the file is
// closed. True when the object was read here.
bool MiloScenePostLoadHook(PPCRegister& r13, PPCRegister& r29, PPCRegister& r30) {
    // r1 from the hooked function's context: rexglue v0.11 passes no r1 to a mid-function
    // hook; it's the hooked function's own context's (the bound one may be band3's, in a call it made)
    const PPCRegister& r1 = band3::sdk::ContextOf(r13).r1;
    uint8_t* base = GuestBase();
    LooseObject loose;
    {
        std::lock_guard lock(g_mutex);
        auto it = g_loose_objects.find(r30.u32);
        if (it == g_loose_objects.end()) return false;
        loose = it->second;
        g_loose_objects.erase(it);
    }
    if (loose.object != r29.u32) {
        FreeStream(r1.u32, r13, base, loose.stream);
        return false;
    }
    PPCContext call = CallContext(r1.u32, r13, 0x400);
    call.r4.u64 = loose.stream;
    CallVirtual(call, base, loose.object, kObject_PostLoad);
    FreeStream(r1.u32, r13, base, loose.stream);
    return true;
}
