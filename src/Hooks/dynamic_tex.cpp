#include "src/Hooks/dynamic_tex.h"

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstring>

REX_EXTERN(operator_new);
REX_EXTERN(DynamicTex____ct);
REX_EXTERN(DynamicTex__sdtor);
REX_EXTERN(RndTex__SetBitmap3);
REX_EXTERN(ObjRefConcrete_Hmx_Object_ObjectDir__SetObjConcrete);

// Addresses are RB3E's Xbox 360 TU5 ones (include/ports_xbox360.h), which match
// this project's function map; layouts are its include/rb3 headers', checked
// against the RB3 decomp.

namespace band3 {

namespace {

constexpr uint32_t kDynamicTex_Size = 0x20;
constexpr uint32_t kDynamicTex_Tex = 0x4;     // RndTex*
constexpr uint32_t kDynamicTex_Mat = 0x14;    // RndMat*
constexpr uint32_t kDynamicTex_Loader = 0x18; // FileLoader*
constexpr uint32_t kRndMat_DiffuseTex = 0x8C; // ObjPtr<RndTex>

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

// context for calling a guest function from a hook: a stack below the
// caller's frame, with its r13 (as band3::Symbol does)
PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

}

void FreeDynamicTex(PPCContext& ctx, uint8_t* base, uint32_t dynamic_tex) {
    // DynamicTex's deleting destructor: its material, loader and texture, its
    // name, then the DynamicTex
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = dynamic_tex;
    call.r4.u64 = 1;
    DynamicTex__sdtor(call, base);
}

uint32_t DynamicTexMat(uint8_t* base, uint32_t dynamic_tex) {
    return Load32(base, dynamic_tex + kDynamicTex_Mat);
}

uint32_t LoadDynamicTex(PPCContext& ctx, uint8_t* base, const std::string& path,
                        const std::string& mat_name) {
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = kDynamicTex_Size;
    operator_new(call, base);
    const uint32_t dynamic_tex = call.r3.u32;
    if (!dynamic_tex) return 0;

    // DynamicTex(DynamicTex*, const char* path, const char* mat_name,
    // bool new_mat, bool z_buffer), the strings below this frame: it copies both
    const uint32_t guest_path = ctx.r1.u32 - 0x300;
    const uint32_t guest_name = ctx.r1.u32 - 0x200;
    std::memcpy(base + guest_path, path.c_str(), path.size() + 1);
    std::memcpy(base + guest_name, mat_name.c_str(), mat_name.size() + 1);
    call = CallContext(ctx, 0x400);
    call.r3.u64 = dynamic_tex;
    call.r4.u64 = guest_path;
    call.r5.u64 = guest_name;
    call.r6.u64 = 1;
    call.r7.u64 = 0;
    DynamicTex____ct(call, base);

    const uint32_t tex = Load32(base, dynamic_tex + kDynamicTex_Tex);
    const uint32_t mat = Load32(base, dynamic_tex + kDynamicTex_Mat);
    const uint32_t loader = Load32(base, dynamic_tex + kDynamicTex_Loader);
    if (!tex || !mat || !loader) {
        REXLOG_WARN("couldn't load {}", path);
        FreeDynamicTex(ctx, base, dynamic_tex);
        return 0;
    }

    // RndTex::SetBitmap(RndTex*, FileLoader*) waits for the file and deletes the
    // loader, so the DynamicTex mustn't delete it again
    call = CallContext(ctx, 0x400);
    call.r3.u64 = tex;
    call.r4.u64 = loader;
    RndTex__SetBitmap3(call, base);
    Store32(base, dynamic_tex + kDynamicTex_Loader, 0);

    // the material's diffuse texture, through ObjPtr's setter, which keeps the
    // texture's references (the material, freed first, lets go of it)
    call = CallContext(ctx, 0x400);
    call.r3.u64 = mat + kRndMat_DiffuseTex;
    call.r4.u64 = tex;
    ObjRefConcrete_Hmx_Object_ObjectDir__SetObjConcrete(call, base);
    return dynamic_tex;
}

}
