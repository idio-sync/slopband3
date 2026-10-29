#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>

// RB3Enhanced's Milo scene mods (source/MiloSceneHooks.c), ported. Addresses
// are RB3E's Xbox 360 TU5 ones (include/ports_xbox360.h), which match this
// project's function map. See docs/integrations.md.

extern "C" void __imp__op_shr_824186F0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BinStream__ReadVector3(PPCContext& ctx, uint8_t* base);
REX_EXTERN(BinStream__ReadEndian);

namespace {

// RndMesh::gRev: the revision of the mesh being read
constexpr uint32_t kRndMesh_gRev = 0x82CC2638;

thread_local bool t_reading_vert = false;

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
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
    if (!t_reading_vert || *rex::memory::GuestPtr<rex::be<int32_t>*>(base, kRndMesh_gRev) != 34) {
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
