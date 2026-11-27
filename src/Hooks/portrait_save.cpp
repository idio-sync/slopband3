#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstring>
#include <string>
#include "src/Game/DataNode.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"

// A tool for making prefab portraits, as Harmonix made theirs: their closet
// cheat "Update prefab's portrait (from closet)" had the closet take its
// portrait (world/meta/closet/portrait.milo's TexRenderer: the character in
// the user's slot, posed, drawn into a 256x512 target with a clear
// background) and, for a prefab being customized, PrefabChar::CachePortraitTex
// saved it with RndTex::SaveBitmap to the prefab's portrait path. Retail turns
// prefab customizing off ({prefab_is_customizable} is always 0), so the
// portrait only ever goes to the user's own character.
//
// With the script variable $band3_portrait_save set to a path (a string), the
// closet panel up takes a portrait (ClosetPanel::TakePortrait, as Create and
// the customize screens' exits do) and saves it there with
// RndTex::SaveBitmap: a 32-bit .bmp of the Xbox's pixels (A, R, G, B bytes),
// under game:\ (so the user data's game folder, in a folder that was there at
// launch), and the variable is cleared. The classic characters' portraits
// were made this way, by a script that gives the closet's character in
// Create Character each one's look ({$c set test_prefab P} {$c copy_prefab}
// {$c start_load FALSE}) and then sets the path. Unset, nothing changes.

extern "C" void __imp__ClosetPanel__Poll(PPCContext& ctx, uint8_t* base);
REX_EXTERN(DataVariable);
REX_EXTERN(RndTex__SaveBitmap);
REX_EXTERN(ClosetPanel__TakePortrait);

namespace {

// ClosetPanel, as TakePortrait and Poll use them: the portrait's
// TexRenderer (its output texture at +80) and the portrait's state (1 asked,
// 2 drawn; Poll gives the texture to the user's character at 2)
constexpr uint32_t kClosetPanel_Renderer = 152;
constexpr uint32_t kClosetPanel_PortraitState = 156;
constexpr uint32_t kTexRenderer_Output = 80;
constexpr const char* kVariable = "band3_portrait_save";

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

// the text $band3_portrait_save holds, or ""
std::string SavePath(PPCContext& ctx, uint8_t* base) {
    PPCContext call = CallContext(ctx, 0x400);
    const uint32_t symbol = band3::Symbol(call, base, kVariable).value(base);
    call = CallContext(ctx, 0x400);
    call.r3.u64 = symbol;
    DataVariable(call, base);
    const uint32_t node = call.r3.u32;
    if (!node || Load32(base, node + 4) != band3::kDataString) return "";
    const uint32_t array = Load32(base, node);
    const uint32_t text = array ? Load32(base, array) : 0;
    return text ? rex::memory::GuestPtr<const char*>(base, text) : "";
}

}  // namespace

extern "C" REX_FUNC(ClosetPanel__Poll) {
    static bool asked = false;  // TakePortrait called for the path set
    const uint32_t self = ctx.r3.u32;
    const uint32_t renderer = self ? Load32(base, self + kClosetPanel_Renderer) : 0;
    const std::string path = renderer ? SavePath(ctx, base) : std::string();
    if (path.empty()) {
        asked = false;
        __imp__ClosetPanel__Poll(ctx, base);
        return;
    }
    if (!asked) {
        PPCContext call = CallContext(ctx, 0x400);
        call.r3.u64 = self;
        ClosetPanel__TakePortrait(call, base);
        asked = true;
    }
    // drawn: Poll gives it to the user's character, if there is one yet (not
    // in Create Character); saved here either way
    const bool drawn = Load32(base, self + kClosetPanel_PortraitState) == 2;
    __imp__ClosetPanel__Poll(ctx, base);
    if (!drawn) return;
    const uint32_t tex = Load32(base, renderer + kTexRenderer_Output);
    if (tex) {
        PPCContext call = CallContext(ctx, 0x600);
        const uint32_t text = ctx.r1.u32 - 0x500;
        std::memcpy(base + text, path.c_str(), path.size() + 1);
        call.r3.u64 = tex;
        call.r4.u64 = text;
        RndTex__SaveBitmap(call, base);
        REXLOG_INFO("Portrait saved: {}", path);
    }
    band3::RunScriptInMainDir(ctx, base, std::string("{set $") + kVariable + " \"\"}");
    asked = false;
}
