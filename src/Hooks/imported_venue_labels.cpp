#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <string>
#include "src/Game/Script.h"
#include "src/Game/imported_venues.h"

// Band-name signs in imported RB1/RB2 venues. An RB3 venue lists its signs in its
// band_name_labels property, and its type's enter handler (hookup_bandname) gives
// each one the band's name. The old set's signs (bandname01.lbl, BandLabel.lbl...)
// sit in a subdir the graft attaches, which that list can't name, so after the
// venue enters, the same call goes to every sign the venue holds, subdirs included
// (ObjectDir's iterate walks them). The graft names each old label's font
// (out/rb12_probe/tools/labelfix.py; RB2's fonts go to ui/resource/fonts converted
// to RB3's font class, labelfonts.py) and hides the host venue's own signs.

extern "C" void __imp__WorldDir__Enter(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kObject_Name = 0x18;
constexpr uint32_t kObject_Dir = 0x1C;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

// A WorldDir's Hmx::Object (a virtual base: the first vbtable entry, at +4, is
// its offset from there), or 0. Enter's `this` isn't the ObjectDir the Object's
// own dir pointer names, so that pointer can't confirm it.
uint32_t DirObject(uint8_t* base, uint32_t dir) {
    const uint32_t table = Load32(base, dir + 4);
    if (table < 0x82000000u || table >= 0x84000000u) return 0;
    const int32_t off = static_cast<int32_t>(Load32(base, table + 4));
    if (off <= 0 || off > 0x10000) return 0;
    return dir + 4 + static_cast<uint32_t>(off);
}

std::string ObjectName(uint8_t* base, uint32_t object) {
    const uint32_t p = Load32(base, object + kObject_Name);
    if (!p) return {};
    if (p < 0x10000u || p >= 0x80000000u) return {};
    std::string s;
    for (uint32_t i = 0; i < 64; i++) {
        const char c = static_cast<char>(base[p + i]);
        if (!c) return s;
        s.push_back(c);
    }
    return {};
}

// RB3's hookup_bandname, for every sign in the venue whose name says it's one
constexpr const char* kScript =
    "{if {&& {exists game} {profile_mgr has_primary_profile}}"
    " {do ($band3_user {{profile_mgr get_primary_profile} get_associated_user})"
    "  {$this iterate BandLabel $band3_lbl"
    "   {if {|| {has_substr {$band3_lbl name} \"andname\"} {has_substr {$band3_lbl name} \"andName\"}"
    "           {has_substr {$band3_lbl name} \"andLabel\"} {has_substr {$band3_lbl name} \"and_name\"}}"
    "    {$band3_lbl set_band_name $band3_user}}}}}";

void AfterEnter(PPCContext& saved, uint8_t* base, uint32_t dir) {
    const uint32_t object = DirObject(base, dir);
    if (!object) return;
    const std::string name = ObjectName(base, object);
    if (name.size() < 5 || (name.compare(name.size() - 4, 4, "_rb1") != 0 &&
                            name.compare(name.size() - 4, 4, "_rb2") != 0))
        return;
    if (!band3::imported_venues::Available(name)) return;
    REXLOG_DEBUG("Imported venue {}: band name on its signs", name);
    band3::RunScriptWithThis(saved, base, object, kScript);
}

}  // namespace

// WorldDir::Enter(r3 = WorldDir*): the venue's enter handler (hookup_bandname) runs inside it
extern "C" REX_FUNC(WorldDir__Enter) {
    const uint32_t dir = ctx.r3.u32;
    PPCContext saved = ctx;
    __imp__WorldDir__Enter(ctx, base);
    AfterEnter(saved, base, dir);
}
