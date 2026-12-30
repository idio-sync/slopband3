#include "overshell_power_off.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/Script.h"
#include "src/Hooks/head_to_head.h"
#include "src/Input/input_system.h"
#include "src/Input/xbox360_wireless_driver.h"
#include "src/Party/party_band.h"

// Turn Off Controller, last in a player's overshell Options (Start on a menu,
// or the pause menu in a song), when their controller is an Xbox 360 wireless
// one band3 reads itself: it turns the controller off, as holding its guide
// button does, and the game then sees it disconnect.
//
// The Options list is filled by the overshell's scripts (OvershellDir's
// setup_options_list and update_in_game_options, ui/overshell/overshell_dir.dta
// in Rock Band 3 Deluxe's repo), each ending {options.lst set_data $options},
// from the Options state's update_view, which OvershellSlot::UpdateView runs.
// So while a slot updates its view, the list's set_data first gets the item
// pushed onto $options. Choosing it reaches the slot as a component_select,
// which the Options state's SELECT_MSG (slot_states.dta) doesn't know, so the
// slot's Handle takes it first. Both scripts run as the slot, whose DataDir is
// its OvershellDir, so options.lst is the list the state's own scripts name.
// rb3-xenon: src/band3/meta_band/OvershellSlot.cpp, src/system/ui/UIList.cpp,
// src/system/os/User.cpp (LocalUser's get_pad_num).

extern "C" void __imp__OvershellSlot__UpdateView(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__OvershellSlot__Handle(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__UIList__Handle(PPCContext& ctx, uint8_t* base);
extern "C" void DataNode__Evaluate(PPCContext& ctx, uint8_t* base);
REX_EXTERN(OvershellSlot__GetUser);
REX_EXTERN(DataSetThis);

namespace band3::overshell_power_off {

namespace {

// Hmx::Object::mName
constexpr uint32_t kObject_Name = 0x18;

// pushes the item onto the list the slot's scripts are about to set, for a
// local player on a controller band3 can turn off
constexpr const char* kAddItem =
    "{if {&& {{$this get_user} is_local} "
    "{band3_can_power_off {{$this get_user} get_pad_num}}} "
    "{push_back $options band3_power_off_controller}}";

// the item chosen: turns the controller off and closes the menu
constexpr const char* kSelected =
    "{if {== {options.lst selected_sym} band3_power_off_controller} "
    "{band3_power_off_controller {{$this get_user} get_pad_num}} "
    "{$this leave_options}}";

// the slot whose view is updating (game thread)
thread_local uint32_t g_updating_slot = 0;
// band3_power_off_controller ran (game thread)
thread_local bool g_chosen = false;

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x100;
    call.r13 = ctx.r13;
    return call;
}

const char* GuestString(uint8_t* base, uint32_t addr) {
    return addr ? reinterpret_cast<const char*>(REX_RAW_ADDR(addr)) : nullptr;
}

const DataNode* Nodes(uint8_t* base, uint32_t array, int at_least) {
    auto* a = reinterpret_cast<const DataArray*>(REX_RAW_ADDR(array));
    if (static_cast<short>(a->mSize) < at_least || !a->mNodes) return nullptr;
    return reinterpret_cast<const DataNode*>(REX_RAW_ADDR(a->mNodes));
}

bool IsSymbol(uint8_t* base, const DataNode& node, const char* name) {
    if (node.type != kDataSymbol) return false;
    const char* text = GuestString(base, node.value);
    return text && std::strcmp(text, name) == 0;
}

// (options.lst set_data $options), as the overshell's scripts send it
bool IsOptionsSetData(uint8_t* base, uint32_t msg) {
    const DataNode* nodes = Nodes(base, msg, 3);
    return nodes && IsSymbol(base, nodes[0], "options.lst") &&
           IsSymbol(base, nodes[1], "set_data") && nodes[2].type == kDataVar;
}

// (component_select <options.lst> <user>)
bool IsOptionsSelect(uint8_t* base, uint32_t msg) {
    const DataNode* nodes = Nodes(base, msg, 3);
    if (!nodes || !IsSymbol(base, nodes[1], "component_select") ||
        nodes[2].type != kDataObject || !nodes[2].value) {
        return false;
    }
    const char* name = GuestString(base, REX_LOAD_U32(nodes[2].value + kObject_Name));
    return name && std::strcmp(name, "options.lst") == 0;
}

// runs the script with $this as the slot, then puts $this back
void RunAsSlot(PPCContext& ctx, uint8_t* base, uint32_t slot, const char* script) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    DataSetThis(call, base);
    const uint32_t old_this = call.r3.u32;

    RunScript(ctx, base, script);

    call = CallContext(ctx);
    call.r3.u64 = old_this;
    DataSetThis(call, base);
}

bool HasUser(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__GetUser(call, base);
    return call.r3.u32 != 0;
}

// the controllers band3 can turn off that play as pad (0-3)
std::vector<input::InputDevice> Controllers(int pad) {
    std::vector<input::InputDevice> out;
    for (const input::InputDevice& device : input::PlayerDevices()) {
        if (device.player == pad + 1 && input::IsXbox360Wireless(device.id)) {
            out.push_back(device);
        }
    }
    return out;
}

// argument 1 of a DTA call as an int, or -1
int PadArg(PPCContext& ctx, uint8_t* base) {
    const uint32_t args = ctx.r4.u32;
    const DataNode* nodes = Nodes(base, args, 2);
    if (!nodes) return -1;
    PPCContext eval = ctx;
    eval.r3.u64 = reinterpret_cast<const DataArray*>(REX_RAW_ADDR(args))->mNodes + sizeof(DataNode);
    DataNode__Evaluate(eval, base);
    auto* n = reinterpret_cast<const DataNode*>(REX_RAW_ADDR(eval.r3.u32));
    return n->type == kDataInt ? static_cast<int32_t>(static_cast<uint32_t>(n->value)) : -1;
}

void ReturnInt(PPCContext& ctx, uint8_t* base, int32_t value) {
    const uint32_t ret = ctx.r3.u32;
    REX_STORE_U32(ret, static_cast<uint32_t>(value));
    REX_STORE_U32(ret + 4, kDataInt);
    ctx.r3.u64 = ret;
}

}  // namespace

void CanPowerOffHandler(PPCContext& ctx, uint8_t* base) {
    const int pad = PadArg(ctx, base);
    ReturnInt(ctx, base, pad >= 0 && !Controllers(pad).empty() ? 1 : 0);
}

void PowerOffHandler(PPCContext& ctx, uint8_t* base) {
    g_chosen = true;
    const int pad = PadArg(ctx, base);
    int count = 0;
    if (pad >= 0) {
        for (const input::InputDevice& device : Controllers(pad)) {
            REXLOG_INFO("Overshell: player {} turns off their {}", pad + 1, device.name);
            if (input::PowerOffXbox360Wireless(device.id)) count++;
        }
    }
    if (count == 0) {
        REXLOG_WARN("Overshell: Turn Off Controller found no controller to turn off on pad {}",
                    pad);
    }
    ReturnInt(ctx, base, count > 0 ? 1 : 0);
}

uint32_t SlotUpdatingView() { return g_updating_slot; }

}  // namespace band3::overshell_power_off

using namespace band3::overshell_power_off;

// OvershellSlot::UpdateView(this): the Options state's update_view fills the
// list from here; Head to Head dims parts in the part list after it
extern "C" REX_FUNC(OvershellSlot__UpdateView) {
    const uint32_t previous = g_updating_slot;
    const uint32_t slot = ctx.r3.u32;
    g_updating_slot = slot;
    __imp__OvershellSlot__UpdateView(ctx, base);
    g_updating_slot = previous;
    band3::head_to_head::OnSlotUpdateView(ctx, base, slot);
    band3::party_queue::OnSlotUpdateView(slot);
}

// DataNode UIList::Handle(this, DataArray* msg, bool warn): r3 is the DataNode
// it returns, r5 msg
extern "C" REX_FUNC(UIList__Handle) {
    const uint32_t slot = g_updating_slot;
    const uint32_t msg = ctx.r5.u32;
    if (slot && msg && IsOptionsSetData(base, msg) && HasUser(ctx, base, slot)) {
        RunAsSlot(ctx, base, slot, kAddItem);
    }
    __imp__UIList__Handle(ctx, base);
}

// DataNode OvershellSlot::Handle(this, DataArray* msg, bool warn): r3 is the
// DataNode it returns, r4 this, r5 msg
extern "C" REX_FUNC(OvershellSlot__Handle) {
    const uint32_t ret = ctx.r3.u32;
    const uint32_t slot = ctx.r4.u32;
    const uint32_t msg = ctx.r5.u32;
    if (msg && IsOptionsSelect(base, msg) && HasUser(ctx, base, slot)) {
        g_chosen = false;
        RunAsSlot(ctx, base, slot, kSelected);
        if (g_chosen) {
            // the state left Options; its SELECT_MSG mustn't see this one
            REX_STORE_U32(ret, 1);
            REX_STORE_U32(ret + 4, band3::kDataInt);
            ctx.r3.u64 = ret;
            return;
        }
    }
    __imp__OvershellSlot__Handle(ctx, base);
}
