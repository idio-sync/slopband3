// Classic clothes (src/Game/classic_clothes_model.h): Rock Band 1/2 clothing
// remade as Rock Band 3 items in the game folder go on the end of the
// creator's catalogue before AssetMgr reads it, as RB3Enhanced's modifiers go
// on the modifiers list (modifiers.cpp), and are named from the list where the
// game's locale has no name (the Locale::Localize hook in modifiers.cpp).

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "classic_clothes.h"
#include "src/Game/Script.h"
#include "src/Game/classic_clothes_model.h"
#include "src/game_writes.h"

extern "C" void __imp__AssetMgr__Init(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BandCharacter__Filter(PPCContext& ctx, uint8_t* base);
extern "C" void ObjectDir__Find_Hmx_Object(PPCContext& ctx, uint8_t* base);
extern "C" void ReplaceRefs(PPCContext& ctx, uint8_t* base);

namespace {

namespace clothes = band3::classic_clothes;

std::mutex g_mutex;
std::map<std::string, std::string, std::less<>> g_text;  // item or item_desc -> text

void AddClassicClothes(PPCContext& ctx, uint8_t* base) {
    const auto bytes = band3::ReadGameFile(clothes::kListFile);
    if (!bytes) return;
    const auto parsed = clothes::Parse(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (parsed.bad_lines) {
        REXLOG_WARN("Classic clothes: {} lines of {} aren't items, so they're skipped", parsed.bad_lines,
                    clothes::kListFile);
    }
    std::map<std::string, std::vector<std::string>> folders;  // listed once per folder
    size_t added = 0, missing = 0;
    for (const clothes::Item& it : parsed.items) {
        const std::string folder = clothes::Folder(it);
        auto found = folders.find(folder);
        if (found == folders.end()) found = folders.emplace(folder, band3::GameFolderFiles(folder)).first;
        const auto& files = found->second;
        if (std::find(files.begin(), files.end(), clothes::FileName(it)) == files.end()) {
            missing++;
            continue;
        }
        band3::RunScript(ctx, base, clothes::Script(it));
        {
            std::lock_guard lock(g_mutex);
            g_text[it.item] = it.name;
            if (!it.description.empty()) g_text[it.item + "_desc"] = it.description;
        }
        added++;
    }
    if (missing) REXLOG_WARN("Classic clothes: {} listed items aren't in the game folder, so they're left out", missing);
    if (added) REXLOG_INFO("Classic clothes: {} items added to the creator's shops", added);
}

// Hmx::Object (rb3-xenon obj/Object.h): name at +0x18, dir at +0x1C; a class
// whose Object is a virtual base finds it through the vbtable at +4
constexpr uint32_t kObject_Name = 0x18;
constexpr uint32_t kObject_Dir = 0x1C;
// BandCharacter::Filter's `this` is BandCharacter's FileMerger callback,
// 0x49C into the BandCharacter (ObjectDir) it merges into
constexpr uint32_t kFilter_ToCharacter = 0x49C;
constexpr uint32_t kMerge_Skip = 3;  // Filter: leave the object out (refs already pointed elsewhere)

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

std::string ReadCString(uint8_t* base, uint32_t p) {
    std::string s;
    if (p < 0x10000) return s;
    for (uint32_t i = 0; i < 128; i++) {
        const char c = static_cast<char>(base[p + i]);
        if (!c) break;
        s.push_back(c);
    }
    return s;
}

// The name of an ObjectDir, whose Hmx::Object is a virtual base
std::string DirName(uint8_t* base, uint32_t dir) {
    const uint32_t table = Load32(base, dir + 4);
    if (table < 0x82000000u || table >= 0x84000000u) return {};
    for (int k = 1; k <= 3; k++) {
        const int32_t off = static_cast<int32_t>(Load32(base, table + 4 * k));
        if (off <= 0 || off > 0x1000) continue;
        const uint32_t object = dir + 4 + static_cast<uint32_t>(off);
        if (Load32(base, object + kObject_Dir) != dir) continue;  // an Object's dir is itself for a dir
        return ReadCString(base, Load32(base, object + kObject_Name));
    }
    return {};
}

std::set<uint32_t> g_classic_dirs;  // outfit files being merged that are classic items

// An outfit's own bones (bone_torso_*, bone_legs_*, bone_hair-*: cloth, straps,
// ponytails), which the merge keeps for the outfit; the skeleton has none of
// these (its bone_hair.mesh excepted). Pointing them at a same-named bone
// already in the character would bind a re-merged item (the closet re-merges on
// a colour change) to the previous merge's leftovers: the leggings came apart.
bool OwnBone(std::string_view name) {
    for (std::string_view p : {"bone_torso", "bone_legs", "bone_hands", "bone_feet", "bone_hair-", "bone_hair_"})
        if (name.substr(0, p.size()) == p) return true;
    return false;
}

// Whether an object comes from a classic item's file. The file's dir is named
// for the item until the merge takes the dir object itself, then nameless; so a
// dir seen with a classic item's name is remembered, and forgotten when the same
// address next turns up under another name (a later file).
bool FromClassicItem(uint8_t* base, uint32_t dir) {
    const std::string name = DirName(base, dir);
    std::lock_guard lock(g_mutex);
    if (!name.empty()) {
        if (g_text.count(name))
            g_classic_dirs.insert(dir);
        else
            g_classic_dirs.erase(dir);
    }
    return g_classic_dirs.count(dir) != 0;
}

}  // namespace

// BandCharacter::Filter(this, Object* obj, ObjectDir* subdir, ObjectDir* dir):
// what becomes of each object of an outfit file merged into a character. A
// Rock Band 3 outfit names the skeleton's bones from char_shared's skeleton and
// the merge points them at the character's own. A classic garment (an RB2 model,
// tools: out/rb12_probe/tools/garment.py) carries its own copy of the skeleton
// instead, which the merge keeps: its meshes would follow those unanimated bones,
// at the origin, and never show. So a classic item's bone the character has is
// left out and its references pointed at the character's, as the merge does for
// the bones it does know (RB2's own extra bones, which the character hasn't
// got, stay the file's: garment.py moves the meshes off them).
extern "C" REX_FUNC(BandCharacter__Filter) {
    const uint32_t self = ctx.r3.u32;
    const uint32_t obj = ctx.r4.u32;
    if (obj) {
        const std::string name = ReadCString(base, Load32(base, obj + kObject_Name));
        const bool classic = FromClassicItem(base, Load32(base, obj + kObject_Dir));
        if (classic && (name.rfind("bone_", 0) == 0 || name.rfind("exo_", 0) == 0) && !OwnBone(name)) {
            PPCContext find = ctx;
            find.r3.u64 = self - kFilter_ToCharacter;
            find.r4.u64 = Load32(base, obj + kObject_Name);
            find.r5.u64 = 0;  // the character's own objects only
            ObjectDir__Find_Hmx_Object(find, base);
            const uint32_t own = find.r3.u32;
            if (own && own != obj) {
                PPCContext replace = ctx;
                replace.r3.u64 = obj;
                replace.r4.u64 = own;
                ReplaceRefs(replace, base);
                ctx.r3.u64 = kMerge_Skip;
                return;
            }
            static std::mutex mutex;
            static std::set<std::string> logged;
            std::lock_guard lock(mutex);
            if (logged.insert(name).second)
                REXLOG_INFO("Classic clothes: {} isn't one of the character's bones, so the item keeps its own", name);
        }
    }
    __imp__BandCharacter__Filter(ctx, base);
}

const char* band3::ClassicClothesText(const char* token) {
    if (!token) return nullptr;
    std::lock_guard lock(g_mutex);
    const std::string_view t(token);
    const auto it = g_text.find(t);
    if (it != g_text.end()) return it->second.c_str();
    // an item RB2 gave no description (cophat_fluffyhair, malegloves_tattoo):
    // none, rather than the token
    constexpr std::string_view kDesc = "_desc";
    if (t.size() > kDesc.size() && t.substr(t.size() - kDesc.size()) == kDesc &&
        g_text.count(t.substr(0, t.size() - kDesc.size())))
        return "";
    return nullptr;
}

// AssetMgr::Init(): makes the AssetMgr, whose constructor reads $syscfg assets
extern "C" REX_FUNC(AssetMgr__Init) {
    AddClassicClothes(ctx, base);
    __imp__AssetMgr__Init(ctx, base);
}
