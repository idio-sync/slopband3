#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/Symbol.h"
#include "src/Game/overshell_lan_play.h"
#include "src/Game/overshell_pc_menu.h"
#include "src/Game/party_mode.h"
#include "src/Hooks/overshell_power_off.h"
#include "src/Net/lan_play.h"
#include "src/Net/online_hooks.h"
#include "src/settings.h"

// The overshell's PC Menu (src/Game/overshell_pc_menu.h) and LAN Play
// (src/Game/overshell_lan_play.h): added to a player's options as the script
// hands them to options.lst, and answered when picked, in the game's code, so
// RB3's scripts and Rock Band 3 Deluxe's need nothing. The list then shows as
// many rows as the slot's frame holds and scrolls past them
// (overshell::OptionsRows). Party mode (src/Game/party_mode.h) takes the
// entries it hides out of the same arrays first, and out of game_options.lst's.
// rb3-xenon, src/system/ui/UIList.cpp (OnSetData) and
// src/band3/meta_band/OvershellSlot.cpp (OnMsg(const UIComponentSelectMsg&)).

extern "C" void __imp__UIList__OnSetData(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__OvershellSlot__OnMsg_825DAD58(PPCContext& ctx, uint8_t* base);
REX_EXTERN(DataArray__Insert);
// DataArray::Remove(this, int index): its other overload, Remove(const
// DataNode&) at 0x8274C4E0, finds the node and branches here with its index
REX_EXTERN(DataArray__Remove_8274C368);
#define DataArray__Remove DataArray__Remove_8274C368
REX_EXTERN(UIList__SelectedSym);
REX_EXTERN(RTDynamicCast);
REX_EXTERN(Synth__Play);
REX_EXTERN(Hmx__Object__Property_8275AE40);
// UIList::SetNumDisplay, unnamed in the symbol map
extern "C" void rex_sub_827F7F70(PPCContext& ctx, uint8_t* base);
#define UIList__SetNumDisplay rex_sub_827F7F70

namespace {

// Hmx::Object::mName
constexpr uint32_t kObject_Name = 0x18;
// Message::mData, after its vtable
constexpr uint32_t kMessage_Data = 4;
// the RTTI type descriptors OvershellSlot's list handlers cast a message's
// component with: Hmx::Object to UIComponent, then UIComponent to UIList
// (OvershellSlot::OnMsg(const UIComponentScrollMsg&), 0x825DAA20)
constexpr uint32_t kType_Object = 0x82C649D4;
constexpr uint32_t kType_UIComponent = 0x82C6C548;
constexpr uint32_t kType_UIList = 0x82C6C530;
// TheSynth, and "overshell_select.cue", as OnMsg(UIComponentSelectMsg) plays it
constexpr uint32_t kTheSynth = 0x82E036FC;
constexpr uint32_t kSelectCue = 0x82CB4DA0;
// OvershellSlot::mDir, its OvershellDir (OvershellSlot::SetInTrackMode)
constexpr uint32_t kOvershellSlot_Dir = 92;
// UIList::mListState and UIListState::mNumDisplay (src/Hooks/mouse_hover.cpp)
constexpr uint32_t kUIList_ListState = 0x188;
constexpr uint32_t kListState_NumDisplay = 0x4;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

std::string_view GuestString(uint8_t* base, uint32_t address) {
    if (!address) return {};
    const char* s = reinterpret_cast<const char*>(REX_RAW_ADDR(address));
    return {s, strnlen(s, 256)};
}

std::string_view ObjectName(uint8_t* base, uint32_t object) {
    return object ? GuestString(base, REX_LOAD_U32(object + kObject_Name)) : std::string_view{};
}

// A UIList's or an ObjectDir's Hmx::Object, its virtual base: its vbtable
// pointer (after its vtable) points at the base's offset from it, second, as
// UIList::Handle finds the object for PathName and OvershellSlot::
// SetInTrackMode its dir's
uint32_t ObjectOf(uint8_t* base, uint32_t object) {
    constexpr uint32_t kVbtablePtr = 4;
    const uint32_t vbtable = REX_LOAD_U32(object + kVbtablePtr);
    return vbtable ? object + kVbtablePtr + REX_LOAD_U32(vbtable + 4) : 0;
}

const band3::DataNode* Nodes(uint8_t* base, uint32_t array) {
    auto* a = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(array));
    return reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(a->mNodes));
}

int Size(uint8_t* base, uint32_t array) {
    return static_cast<short>(reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(array))->mSize);
}

// the array a (<list> set_data <array> ...) message gives: a literal one, or
// a variable's ($options, as both scripts have it), without running anything;
// `variable_only`: only a variable's, which the script made afresh
uint32_t SetDataArray(uint8_t* base, uint32_t msg, bool variable_only = false) {
    if (Size(base, msg) < 3) return 0;
    const band3::DataNode& node = Nodes(base, msg)[2];
    if (node.type == band3::kDataArray) return variable_only ? 0u : static_cast<uint32_t>(node.value);
    if (node.type != band3::kDataVar || !node.value) return 0;
    auto* var = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(node.value));
    return var->type == band3::kDataArray ? static_cast<uint32_t>(var->value) : 0;
}

// a symbol per node, empty for anything else
std::vector<std::string_view> Entries(uint8_t* base, uint32_t array) {
    std::vector<std::string_view> entries;
    const int size = Size(base, array);
    const band3::DataNode* nodes = Nodes(base, array);
    for (int i = 0; i < size; i++) {
        entries.push_back(nodes[i].type == band3::kDataSymbol ? GuestString(base, nodes[i].value)
                                                              : std::string_view{});
    }
    return entries;
}

// 16 bytes of guest memory for a node to insert and a symbol to read back; the
// hooks run on the game thread only
uint32_t Scratch() {
    static const uint32_t scratch = rex::system::kernel_memory()->SystemHeapAlloc(16, 8);
    return scratch;
}

// PC Menu's and LAN Play's symbols (the interned strings), made once each
uint32_t PcMenuSymbol(PPCContext& ctx, uint8_t* base) {
    static uint32_t symbol = 0;
    if (!symbol) symbol = band3::Symbol(ctx, base, band3::overshell::kPcMenu.data()).value(base);
    return symbol;
}

uint32_t LanPlaySymbol(PPCContext& ctx, uint8_t* base) {
    static uint32_t symbol = 0;
    if (!symbol) symbol = band3::Symbol(ctx, base, band3::overshell_lan_play::kLanPlay.data()).value(base);
    return symbol;
}

// the OvershellDir property the options list's rows go by
uint32_t TrackModeSymbol(PPCContext& ctx, uint8_t* base) {
    static uint32_t symbol = 0;
    if (!symbol) symbol = band3::Symbol(ctx, base, "in_track_mode").value(base);
    return symbol;
}

// A symbol into the array at `index`; false when it couldn't be
bool InsertSymbol(PPCContext& ctx, uint8_t* base, uint32_t array, size_t index, uint32_t symbol) {
    const uint32_t node = Scratch();
    if (!symbol || !node) return false;
    REX_STORE_U32(node, symbol);
    REX_STORE_U32(node + 4, band3::kDataSymbol);
    // DataArray::Insert(this, int index, const DataNode&)
    PPCContext call = CallContext(ctx);
    call.r3.u64 = array;
    call.r4.u64 = index;
    call.r5.u64 = node;
    DataArray__Insert(call, base);
    return true;
}

// The slot's OvershellDir's in_track_mode, as OvershellSlot::SetInTrackMode
// sets it: true while the slot sits over a song's track
bool InTrackMode(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    const uint32_t dir = REX_LOAD_U32(slot + kOvershellSlot_Dir);
    const uint32_t object = dir ? ObjectOf(base, dir) : 0;
    if (!object) return false;
    // DataNode* Hmx::Object::Property(this, Symbol, bool fail)
    PPCContext call = CallContext(ctx);
    call.r3.u64 = object;
    call.r4.u64 = TrackModeSymbol(ctx, base);
    call.r5.u64 = 0;
    Hmx__Object__Property_8275AE40(call, base);
    const uint32_t node = call.r3.u32;
    return node && REX_LOAD_U32(node + 4) == band3::kDataInt && REX_LOAD_U32(node) != 0;
}

// Shows as many of the options list's rows as its frame holds
// (overshell::OptionsRows), past which the list scrolls; the scene's own
// count, kept from the first time each list is seen, comes back over the
// track. Only as a slot updates its view, which knows where it sits; the
// overshell also sets the lists as it loads.
void FitRows(PPCContext& ctx, uint8_t* base, uint32_t list) {
    const uint32_t slot = band3::overshell_power_off::SlotUpdatingView();
    if (!slot) return;
    static std::unordered_map<uint32_t, int> scene_rows;
    const int shown = static_cast<int32_t>(REX_LOAD_U32(list + kUIList_ListState + kListState_NumDisplay));
    const int scene = scene_rows.try_emplace(list, shown).first->second;
    const int rows = band3::overshell::OptionsRows(scene, InTrackMode(ctx, base, slot));
    if (rows == shown || rows <= 0) return;

    // UIList::SetNumDisplay(this, int): the state's count, then the list's
    // Update, which lays its rows out again
    PPCContext call = CallContext(ctx);
    call.r3.u64 = list;
    call.r4.s64 = rows;
    UIList__SetNumDisplay(call, base);
    REXLOG_DEBUG("overshell: options list shows {} rows (was {})", rows, shown);
}

// Party mode's entries out of a list the script built for this set_data
// ($options, made afresh each time, so the script's own arrays stay whole)
void RemovePartyEntries(PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t array,
                        const band3::party::Hidden& hidden) {
    const std::vector<std::string_view> entries = Entries(base, array);
    const std::vector<size_t> remove = band3::party::EntriesToRemove(name, entries, hidden);
    // said once for each list's set of entries taken out, not every update
    static std::unordered_map<std::string, std::string> said;
    std::string taken;
    for (const size_t index : remove) taken += (taken.empty() ? "" : " ") + std::string(entries[index]);
    if (std::string& last = said[std::string(name)]; last != taken) {
        last = taken;
        if (!taken.empty()) REXLOG_INFO("overshell: party mode takes out of {}: {}", name, taken);
    }
    for (const size_t index : remove) {
        // DataArray::Remove(this, int index)
        PPCContext call = CallContext(ctx);
        call.r3.u64 = array;
        call.r4.u64 = index;
        DataArray__Remove(call, base);
    }
}

// the Options the overshell's Options entry opens: game_options.lst, with one
// of setup_game_options_list's own entries
bool IsGameOptions(std::string_view name, std::span<const std::string_view> entries) {
    return name == "game_options.lst" &&
           std::ranges::find(entries, std::string_view("overshell_av_settings")) != entries.end();
}

void AddEntries(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t msg) {
    const std::string_view name = ObjectName(base, ObjectOf(base, list));
    const band3::party::Hidden hidden(REXCVAR_GET(party_mode), REXCVAR_GET(party_hidden_items));
    if (name == "game_options.lst" && hidden.Any()) {
        const uint32_t array = SetDataArray(base, msg, true);
        if (array && IsGameOptions(name, Entries(base, array))) {
            RemovePartyEntries(ctx, base, name, array, hidden);
        }
        return;
    }
    if (name != band3::overshell::kOptionsList) return;
    const uint32_t array = SetDataArray(base, msg);
    if (!array) return;
    if (!band3::overshell::IsOvershellOptions(name, Entries(base, array))) return;
    if (hidden.Any() && SetDataArray(base, msg, true)) RemovePartyEntries(ctx, base, name, array, hidden);

    // LAN Play below Play Online first, then PC Menu above Leave, each placed
    // in the array as it is by then; neither while party mode hides it
    const bool lan_running = band3::online::Liveless() && band3::lan::Running();
    if (const auto index = band3::overshell_lan_play::LanPlayIndex(Entries(base, array), lan_running);
        index && !hidden("lan_play") && InsertSymbol(ctx, base, array, *index, LanPlaySymbol(ctx, base))) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            REXLOG_INFO("overshell: LAN Play added to the players' options");
        }
    }
    if (const auto index = band3::overshell::PcMenuIndex(Entries(base, array));
        index && !hidden("pc_menu") && InsertSymbol(ctx, base, array, *index, PcMenuSymbol(ctx, base))) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            REXLOG_INFO("overshell: PC Menu added to the players' options");
        }
    }
    FitRows(ctx, base, list);
}

// __RTDynamicCast(object, vfdelta, from, to, is_reference): the object as
// `to`, or 0
uint32_t Cast(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t from, uint32_t to) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = object;
    call.r4.u64 = 0;
    call.r5.u64 = from;
    call.r6.u64 = to;
    call.r7.u64 = 0;
    RTDynamicCast(call, base);
    return call.r3.u32;
}

// the entry a (component_select <component> <user>) message picks in
// options.lst, or empty for another list's
std::string_view PickedEntry(PPCContext& ctx, uint8_t* base, uint32_t message) {
    const uint32_t msg = REX_LOAD_U32(message + kMessage_Data);
    if (!msg || Size(base, msg) < 3) return {};
    const band3::DataNode& node = Nodes(base, msg)[2];
    if (node.type != band3::kDataObject || !node.value) return {};
    const uint32_t component = node.value;
    if (ObjectName(base, component) != band3::overshell::kOptionsList) return {};

    // as the game casts it: to UIComponent, then to UIList
    const uint32_t ui_component = Cast(ctx, base, component, kType_Object, kType_UIComponent);
    const uint32_t list = ui_component ? Cast(ctx, base, ui_component, kType_UIComponent, kType_UIList) : 0;
    const uint32_t scratch = Scratch();
    if (!list || !scratch) return {};
    const uint32_t out = scratch + 8;

    // Symbol UIList::SelectedSym(this, bool fail), returned through r3
    PPCContext call = CallContext(ctx);
    call.r3.u64 = out;
    call.r4.u64 = list;
    call.r5.u64 = 0;
    REX_STORE_U32(out, 0);
    UIList__SelectedSym(call, base);
    return GuestString(base, REX_LOAD_U32(out));
}

void PlaySelectCue(PPCContext& ctx, uint8_t* base) {
    const uint32_t synth = REX_LOAD_U32(kTheSynth);
    if (!synth) return;
    // Synth::Play(this, const char* name, float volume, float pan, float transpose)
    PPCContext call = CallContext(ctx);
    call.r3.u64 = synth;
    call.r4.u64 = kSelectCue;
    call.f1.f64 = 0.0;
    call.f2.f64 = 0.0;
    call.f3.f64 = 0.0;
    Synth__Play(call, base);
}

}  // namespace

// DataNode UIList::OnSetData(this, DataArray* msg): r3 is the DataNode it
// returns, r4 this, r5 (<list> set_data <array> ...). LAN Play and PC Menu go
// into the array before the list takes it.
extern "C" REX_FUNC(UIList__OnSetData) {
    const uint32_t list = ctx.r4.u32;
    const uint32_t msg = ctx.r5.u32;
    if (list && msg) AddEntries(ctx, base, list, msg);
    __imp__UIList__OnSetData(ctx, base);
}

// DataNode OvershellSlot::OnMsg(this, const UIComponentSelectMsg&): r3 is the
// DataNode it returns, r4 this, r5 the message. PC Menu opens band3's pause
// menu, LAN Play the Rooms menu's LAN GAMES (the UI thread takes the game
// online first, as a join from that list does: online::GoOnline waits for
// this thread), each with the overshell's select sound; the overshell stays
// as it is, so in a song the song stays paused under it. Other picks go to
// the slot's state as before.
extern "C" REX_FUNC(OvershellSlot__OnMsg_825DAD58) {
    const uint32_t ret = ctx.r3.u32;
    const uint32_t message = ctx.r5.u32;
    const std::string_view picked = message ? PickedEntry(ctx, base, message) : std::string_view{};
    if (picked == band3::overshell::kPcMenu) {
        REXLOG_INFO("overshell: PC Menu picked; opening the pause menu");
        band3::overshell::RequestPcMenu();
    } else if (picked == band3::overshell_lan_play::kLanPlay) {
        REXLOG_INFO("overshell: LAN Play picked; opening the LAN games");
        band3::overshell_lan_play::RequestLanPlay();
    } else {
        __imp__OvershellSlot__OnMsg_825DAD58(ctx, base);
        return;
    }

    PlaySelectCue(ctx, base);
    REX_STORE_U32(ret, 1);
    REX_STORE_U32(ret + 4, band3::kDataInt);
    ctx.r3.u64 = ret;
}
