// Classic clothes (src/Game/classic_clothes_model.h): Rock Band 1/2 clothing
// remade as Rock Band 3 items in the game folder go on the end of the
// creator's catalogue before AssetMgr reads it, as RB3Enhanced's modifiers go
// on the modifiers list (modifiers.cpp), and are named from the list where the
// game's locale has no name (the Locale::Localize hook in modifiers.cpp).

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include "classic_clothes.h"
#include "src/Game/Script.h"
#include "src/Game/classic_clothes_model.h"
#include "src/game_writes.h"

extern "C" void __imp__AssetMgr__Init(PPCContext& ctx, uint8_t* base);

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

}  // namespace

const char* band3::ClassicClothesText(const char* token) {
    if (!token) return nullptr;
    std::lock_guard lock(g_mutex);
    const auto it = g_text.find(std::string_view(token));
    return it == g_text.end() ? nullptr : it->second.c_str();
}

// AssetMgr::Init(): makes the AssetMgr, whose constructor reads $syscfg assets
extern "C" REX_FUNC(AssetMgr__Init) {
    AddClassicClothes(ctx, base);
    __imp__AssetMgr__Init(ctx, base);
}
