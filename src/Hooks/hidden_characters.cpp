#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>
#include "src/Content/character_list.h"
#include "src/Game/Symbol.h"
#include "src/Hooks/custom_characters.h"
#include "src/settings.h"

// Characters the player has turned off (hidden_characters): out of the game's
// lists and its random picks, and replaced where a saved slot names one. They
// stay in PrefabMgr's list: saved characters, and other players', are found
// there by name, and what asks doesn't all check for none. So the hooks here
// change what's seen of the list, not the list. Also writes what the launcher
// lists (character_list.h). See
// docs/superpowers/specs/2026-10-31-hidden-characters-design.md.

extern "C" void __imp__PrefabMgr__GetPrefabs(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PrefabMgr__GetAvailablePrefabs(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PrefabMgr__GetPrefab(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PrefabMgr__AssignPrefabsToSlots(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__PrefabMgr__Poll(PPCContext& ctx, uint8_t* base);
REX_EXTERN(Locale__Localize);

namespace {

constexpr uint32_t kTheLocale = 0x82E07138;  // Locale object

// PrefabMgr
constexpr uint32_t kPrefabMgr_Prefabs = 40;  // vector<PrefabChar*>
constexpr uint32_t kPrefabMgr_Slots = 88;    // vector<PrefabChar*>, what AssignPrefabsToSlots fills
// a stlport vector
constexpr uint32_t kVector_Begin = 0;
constexpr uint32_t kVector_End = 4;
// PrefabChar
constexpr uint32_t kPrefabChar_Desc = 24;  // BandCharDesc*
// BandCharDesc (custom_characters.cpp)
constexpr uint32_t kBandCharDesc_Vtable2 = 0x8;  // the vtable whose +4 places its name
constexpr uint32_t kBandCharDesc_Gender = 0x10;  // Symbol: male, female
constexpr uint32_t kObject_Name = 32;

// AssignPrefabsToSlots shuffles indices in an int[256] on its stack, unchecked
constexpr size_t kMostToAssign = 256;

using Names = std::unordered_set<std::string>;

std::mutex g_mutex;
std::shared_ptr<const Names> g_hidden = std::make_shared<Names>();
std::atomic<uint32_t> g_version{0};

void Follow(std::string_view list) {
    const std::vector<std::string> names = band3::content::SplitHiddenCharacters(list);
    auto hidden = std::make_shared<Names>(names.begin(), names.end());
    {
        std::lock_guard lock(g_mutex);
        g_hidden = std::move(hidden);
    }
    g_version++;
}

// the setting, changed on the UI thread, as a set the game thread reads
std::shared_ptr<const Names> Hidden() {
    static std::once_flag following;
    std::call_once(following, [] {
        rex::cvar::RegisterChangeCallback("hidden_characters",
                                          [](std::string_view, std::string_view value) { Follow(value); });
        Follow(REXCVAR_GET(hidden_characters));
    });
    std::lock_guard lock(g_mutex);
    return g_hidden;
}

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::be<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::be<uint32_t>*>(base, addr) = value;
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : "";
}

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

std::vector<uint32_t> ReadVector(uint8_t* base, uint32_t vector, size_t from = 0) {
    const uint32_t begin = Load32(base, vector + kVector_Begin);
    const uint32_t end = Load32(base, vector + kVector_End);
    std::vector<uint32_t> out;
    for (uint32_t at = begin + uint32_t(from) * 4; at < end; at += 4) out.push_back(Load32(base, at));
    return out;
}

// in place of the vector's items from `from` on; fewer than it held, so its
// storage has room
void WriteVector(uint8_t* base, uint32_t vector, const std::vector<uint32_t>& items, size_t from = 0) {
    uint32_t at = Load32(base, vector + kVector_Begin) + uint32_t(from) * 4;
    for (const uint32_t item : items) {
        Store32(base, at, item);
        at += 4;
    }
    Store32(base, vector + kVector_End, at);
}

size_t VectorSize(uint8_t* base, uint32_t vector) {
    return (Load32(base, vector + kVector_End) - Load32(base, vector + kVector_Begin)) / 4;
}

uint32_t DescOf(uint8_t* base, uint32_t prefab) { return Load32(base, prefab + kPrefabChar_Desc); }

// as PrefabChar::GetPrefabName reads it
const char* NameOf(uint8_t* base, uint32_t prefab) {
    const uint32_t desc = DescOf(base, prefab);
    const uint32_t offset = Load32(base, Load32(base, desc + kBandCharDesc_Vtable2) + 4);
    return GuestStr(base, Load32(base, desc + offset + kObject_Name));
}

uint32_t GenderOf(uint8_t* base, uint32_t prefab) {
    return Load32(base, DescOf(base, prefab) + kBandCharDesc_Gender);
}

std::vector<uint32_t> Without(uint8_t* base, const std::vector<uint32_t>& prefabs, const Names& hidden) {
    std::vector<uint32_t> out;
    for (const uint32_t prefab : prefabs) {
        if (!hidden.contains(NameOf(base, prefab))) out.push_back(prefab);
    }
    return out;
}

// what the original just added to `vector`, past the `had` it held, without
// the hidden ones
void DropHidden(uint8_t* base, uint32_t vector, size_t had) {
    const std::shared_ptr<const Names> hidden = Hidden();
    if (hidden->empty()) return;
    const std::vector<uint32_t> added = ReadVector(base, vector, had);
    const std::vector<uint32_t> kept = Without(base, added, *hidden);
    WriteVector(base, vector, kept, had);
    REXLOG_DEBUG("Hidden characters: the list shows {} of {}", kept.size(), added.size());
}

// who shows for a hidden character: one of the same gender, the same one
// while the list doesn't change; 0 for none
uint32_t StandInFor(uint8_t* base, uint32_t mgr, uint32_t prefab, const char* name, const Names& hidden) {
    const uint32_t gender = GenderOf(base, prefab);
    std::vector<uint32_t> same;
    for (const uint32_t other : Without(base, ReadVector(base, mgr + kPrefabMgr_Prefabs), hidden)) {
        if (GenderOf(base, other) == gender) same.push_back(other);
    }
    if (same.empty()) return 0;
    return same[band3::content::StandInIndex(name, same.size())];
}

// the characters the launcher lists, by the name the game shows, kept in the
// user data root
void ListCharacters(PPCContext& ctx, uint8_t* base, const std::vector<uint32_t>& prefabs) {
    namespace content = band3::content;
    const std::vector<std::string> custom = band3::CustomCharacters();
    std::vector<content::ListedCharacter> listed;
    for (const uint32_t prefab : prefabs) {
        const std::string name = NameOf(base, prefab);
        // Locale::Localize(Locale*, Symbol, bool fail) -> const char*, null for none
        const uint32_t symbol = band3::Symbol(ctx, base, name.c_str()).value(base);
        PPCContext call = CallContext(ctx, 0x100);
        call.r3.u64 = kTheLocale;
        call.r4.u64 = symbol;
        call.r5.u64 = 0;
        Locale__Localize(call, base);
        const std::string title =
            call.r3.u32 ? content::CleanCharacterTitle(GuestStr(base, call.r3.u32)) : std::string();
        const std::string_view source = content::IsStockCharacter(name)                ? content::kSourceStock
                                        : std::ranges::find(custom, name) != custom.end() ? content::kSourceCustom
                                                                                          : content::kSourceDeluxe;
        listed.push_back({name, title.empty() ? content::TidyCharacterName(name) : title, std::string(source)});
    }
    content::KeepCharacters(listed);
    REXLOG_INFO("Characters: {} of {} listed, kept for the launcher", listed.size(), prefabs.size());
}

}  // namespace

// PrefabMgr::GetPrefabs(PrefabMgr*, vector<PrefabChar*>* out): every prefab,
// for the character lists
extern "C" REX_FUNC(PrefabMgr__GetPrefabs) {
    const uint32_t out = ctx.r4.u32;
    const size_t had = VectorSize(base, out);
    __imp__PrefabMgr__GetPrefabs(ctx, base);
    DropHidden(base, out, had);
}

// PrefabMgr::GetAvailablePrefabs(PrefabMgr*, vector<PrefabChar*>* out): those
// no other player has
extern "C" REX_FUNC(PrefabMgr__GetAvailablePrefabs) {
    const uint32_t out = ctx.r4.u32;
    const size_t had = VectorSize(base, out);
    __imp__PrefabMgr__GetAvailablePrefabs(ctx, base);
    DropHidden(base, out, had);
}

// PrefabMgr::GetPrefab(PrefabMgr*, Symbol name) -> PrefabChar*, how a saved
// character is found: a hidden one comes back as its stand-in
extern "C" REX_FUNC(PrefabMgr__GetPrefab) {
    const uint32_t mgr = ctx.r3.u32;
    __imp__PrefabMgr__GetPrefab(ctx, base);
    const uint32_t prefab = ctx.r3.u32;
    if (!prefab) return;
    const std::shared_ptr<const Names> hidden = Hidden();
    if (hidden->empty()) return;
    const char* name = NameOf(base, prefab);
    if (!hidden->contains(name)) return;
    const uint32_t stand_in = StandInFor(base, mgr, prefab, name, *hidden);
    if (!stand_in) return;
    ctx.r3.u64 = stand_in;
    // once for each: the game asks often
    static std::unordered_set<std::string> logged;
    if (logged.insert(name).second) {
        REXLOG_INFO("Hidden characters: {} shows as {}", name, NameOf(base, stand_in));
    }
}

// PrefabMgr::AssignPrefabsToSlots(PrefabMgr*): picks the session musicians at
// random from the prefabs, as the game boots and when Rock Band 3 Deluxe
// rotates the backup band. It sees only those it may pick, and no more than
// its array holds, then the list is put back.
extern "C" REX_FUNC(PrefabMgr__AssignPrefabsToSlots) {
    const uint32_t mgr = ctx.r3.u32;
    const uint32_t list = mgr + kPrefabMgr_Prefabs;
    const std::vector<uint32_t> all = ReadVector(base, list);
    const std::shared_ptr<const Names> hidden = Hidden();
    if (hidden->empty() && all.size() <= kMostToAssign) {
        __imp__PrefabMgr__AssignPrefabsToSlots(ctx, base);
        return;
    }
    std::vector<uint32_t> shown = Without(base, all, *hidden);
    if (shown.size() > kMostToAssign) {
        static std::mt19937 random(0x62336368);
        std::ranges::shuffle(shown, random);
        shown.resize(kMostToAssign);
    }
    WriteVector(base, list, shown);
    __imp__PrefabMgr__AssignPrefabsToSlots(ctx, base);
    WriteVector(base, list, all);

    std::string slots;
    for (const uint32_t prefab : ReadVector(base, mgr + kPrefabMgr_Slots)) {
        slots += slots.empty() ? "" : ", ";
        slots += NameOf(base, prefab);
    }
    REXLOG_INFO("Hidden characters: {} of {} can be picked, the slots are {}", shown.size(), all.size(), slots);
}

// PrefabMgr::Poll(PrefabMgr*), each frame: lists the characters once there are
// some, and picks again when a character the slots hold has just been hidden.
// Those on stage change at the game's next character update.
extern "C" REX_FUNC(PrefabMgr__Poll) {
    const uint32_t mgr = ctx.r3.u32;
    __imp__PrefabMgr__Poll(ctx, base);

    static bool listed = false;
    if (!listed) {
        const std::vector<uint32_t> prefabs = ReadVector(base, mgr + kPrefabMgr_Prefabs);
        if (!prefabs.empty()) {
            listed = true;
            ListCharacters(ctx, base, prefabs);
        }
    }

    const std::shared_ptr<const Names> hidden = Hidden();
    static uint32_t seen = 0;
    const uint32_t version = g_version;
    if (version == seen) return;
    seen = version;
    if (Without(base, ReadVector(base, mgr + kPrefabMgr_Slots), *hidden).size() ==
        VectorSize(base, mgr + kPrefabMgr_Slots)) {
        return;
    }
    PPCContext call = CallContext(ctx, 0x100);
    call.r3.u64 = mgr;
    PrefabMgr__AssignPrefabsToSlots(call, base);
}
