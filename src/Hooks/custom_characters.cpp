#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include "src/game_writes.h"
#include "src/Hooks/loose_name.h"

// RB3Enhanced's custom characters (source/MiloSceneHooks.c), ported: a head
// for prefabs that hide their own. Addresses are RB3E's Xbox 360 TU5 ones
// (include/ports_xbox360.h), which match this project's function map; layouts
// are its include/rb3/BandCharDesc.h, checked against the generated
// BandCharDesc::MakeOutfitPath and Outfit::GetPiece. See docs/integrations.md.

extern "C" void __imp__BandCharDesc__MakeOutfitPath(PPCContext& ctx, uint8_t* base);
REX_EXTERN(FilePath__Set);
REX_EXTERN(FileExists);

namespace {

// BandCharDesc
constexpr uint32_t kBandCharDesc_Gender = 0x10;    // Symbol: male, female
constexpr uint32_t kBandCharDesc_HideHead = 0x20;  // bool, its Head's

// the String MakeOutfitPath passes FilePath::Set as the root, its chars at +8
constexpr uint32_t kOutfitPathRoot = 0x82E06E14;
constexpr uint32_t kString_Chars = 8;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::be<uint32_t>*>(base, addr);
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : nullptr;
}

// context for calling a guest function from a hook: a stack below the
// caller's frame, with its r13 (as band3::Symbol does)
PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

// whether the game can read the ARK path `gen_path` (a gen/..._xbox one): a
// loose file, or one in the ARK
bool GameHas(PPCContext& ctx, uint8_t* base, const std::string& gen_path) {
    if (band3::GameFileExists(band3::LooseName(gen_path))) return true;
    const uint32_t guest_path = ctx.r1.u32 - 0x300;
    std::memcpy(base + guest_path, gen_path.c_str(), gen_path.size() + 1);
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = guest_path;
    call.r4.u64 = 0;
    FileExists(call, base);
    return (call.r3.u32 & 0xFF) != 0;
}

// FilePath::Set(out, root, path), as MakeOutfitPath ends
void SetOutfitPath(PPCContext& ctx, uint8_t* base, uint32_t out, const std::string& path) {
    const uint32_t guest_path = ctx.r1.u32 - 0x300;
    std::memcpy(base + guest_path, path.c_str(), path.size() + 1);
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = out;
    call.r4.u64 = Load32(base, kOutfitPathRoot + kString_Chars);
    call.r5.u64 = guest_path;
    FilePath__Set(call, base);
}

std::atomic<bool> g_head_logged[2];

}  // namespace

// BandCharDesc::MakeOutfitPath(BandCharDesc*, Symbol part, FilePath* out): the
// .milo a character's part is loaded from, or "" for none. A prefab whose
// description hides its head (one made whole in a single scene) gets no head;
// with a char/main/head/<gender>/head_custom.milo in the game, RB3E loads that
// as the head instead, as this does.
extern "C" REX_FUNC(BandCharDesc__MakeOutfitPath) {
    const uint32_t desc = ctx.r3.u32;
    const uint32_t out = ctx.r5.u32;
    const char* part = GuestStr(base, ctx.r4.u32);
    if (desc && out && part && std::strcmp(part, "head") == 0 && base[desc + kBandCharDesc_HideHead]) {
        const char* gender = GuestStr(base, Load32(base, desc + kBandCharDesc_Gender));
        const bool female = gender && std::strcmp(gender, "female") == 0;        if (gender && (female || std::strcmp(gender, "male") == 0)) {
            const std::string folder = std::string("char/main/head/") + gender + "/";
            if (GameHas(ctx, base, folder + "gen/head_custom.milo_xbox")) {
                const std::string path = folder + "head_custom.milo";
                if (!g_head_logged[female].exchange(true)) {
                    REXLOG_INFO("Custom head: {} for {} prefabs that hide their own", path, gender);
                }
                SetOutfitPath(ctx, base, out, path);
                return;
            }
        }
    }
    __imp__BandCharDesc__MakeOutfitPath(ctx, base);
}
