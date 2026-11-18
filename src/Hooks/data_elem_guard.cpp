#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include "src/Game/DataNode.h"

// Gives {elem $x $i} an int 0 when $x isn't an array, instead of crashing,
// and guards {set} and {set_elem} as RB3Enhanced does (source/DataDebug.c).
//
// DataGetElem ({elem $array $i}) takes its first argument's value as a
// DataArray* without checking its type, as the retail build does throughout.
// Rock Band 3 Deluxe's album art shuffles (world_objects.dta's music library
// shot and dx_funcs.dta's roll_splash_art) pick
// {elem {random_elem {find $syscfg missing_song_data}} 0}: random_elem can pick
// index 0, the list's own tag, the symbol missing_song_data, so elem reads that
// symbol's text as an array and the first four bytes, "miss", as its nodes.
// Guest 0x6D697373 isn't mapped here, so the game crashed: about one time in
// 80 that the music library showed outside a song, and one in 180 at the
// splash screen.
//
// So this does what DataGetElem does, and for a value that isn't an array (or
// a command or a property, which hold one) it returns the int 0, as a default
// DataNode, and warns once for each script line. Deluxe's shuffle then looks
// for album art named "0", doesn't find it, and picks again.

// RB3E also gives elem and set_elem 0 for an index outside the array, which
// the game reads or writes past its end, and {set} 0 for a first argument
// that's neither a variable nor a property, whose value the game would write
// through as a variable's pointer. Rock Band 3 Deluxe is made on RB3E, with
// these checks in place.

REX_EXTERN(DataNode__Int);
REX_EXTERN(DataNode__Evaluate);
REX_EXTERN(DataNode__ct_8274A9D0);
REX_EXTERN(DataNode__op_assign);
extern "C" void __imp__DataSet(PPCContext& ctx, uint8_t* base);

namespace {

// DataArray (src/Game/DataArray.h)
constexpr uint32_t kDataArray_Nodes = 0x0;
constexpr uint32_t kDataArray_File = 0x4;  // Symbol
constexpr uint32_t kDataArray_Size = 0x8;  // short
constexpr uint32_t kDataArray_Line = 0xC;  // short

// DataGetElem's and DataSetElem's own frames, as the game's code makes them
constexpr uint32_t kFrame = 112;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

std::string_view GuestString(uint8_t* base, uint32_t addr) {
    if (!addr) return {};
    return rex::memory::GuestPtr<const char*>(base, addr);
}

bool HoldsArray(uint32_t type) {
    return type == band3::kDataArray || type == band3::kDataCommand || type == band3::kDataProperty;
}

int16_t Load16(uint8_t* base, uint32_t addr) {
    return static_cast<int16_t>(*rex::memory::GuestPtr<rex::BE<uint16_t>*>(base, addr));
}

// a script command's file and line
std::string Where(uint8_t* base, uint32_t command) {
    const std::string_view file = GuestString(base, Load32(base, command + kDataArray_File));
    return std::string(file.empty() ? "?" : file) + ":" + std::to_string(Load16(base, command + kDataArray_Line));
}

// once for each command, by its file and line
void WarnOnce(uint8_t* base, uint32_t command, std::string_view what) {
    const std::string where = Where(base, command);
    static std::mutex mutex;
    static std::set<std::string> warned;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!warned.insert(where).second) return;
    }
    REXLOG_WARN("Script {}: {}; it gives 0 instead (warned once)", where, what);
}

// what a node that isn't an array is, for a warning
std::string NotArray(uint8_t* base, std::string_view command_name, uint32_t type, uint32_t value) {
    if (type == band3::kDataSymbol || type == band3::kDataString) {
        return std::string(command_name) + " of \"" + std::string(GuestString(base, value)) + "\", which isn't an array";
    }
    return std::string(command_name) + " of a node of type " + std::to_string(type) + ", which isn't an array";
}

bool InRange(uint8_t* base, uint32_t array, int32_t index) {
    return index >= 0 && index < Load16(base, array + kDataArray_Size);
}

void SetInt0(uint8_t* base, uint32_t result) {
    Store32(base, result, 0);
    Store32(base, result + 4, band3::kDataInt);
}

}  // namespace

// DataGetElem(DataNode* result, DataArray* command): {elem $array $i}
extern "C" REX_FUNC(DataGetElem) {
    const uint32_t result = ctx.r3.u32;
    const uint32_t command = ctx.r4.u32;
    const uint32_t nodes = Load32(base, command + kDataArray_Nodes);
    const uint32_t r1 = ctx.r1.u32;
    ctx.r1.u32 = r1 - kFrame;
    Store32(base, ctx.r1.u32, r1);

    // the index first, then the array, in the game's order
    ctx.r3.u64 = nodes + 2 * sizeof(band3::DataNode);
    DataNode__Int(ctx, base);
    const int32_t index = ctx.r3.s32;
    ctx.r3.u64 = nodes + 1 * sizeof(band3::DataNode);
    DataNode__Evaluate(ctx, base);
    const uint32_t evaluated = ctx.r3.u32;
    const uint32_t value = Load32(base, evaluated);
    const uint32_t type = Load32(base, evaluated + 4);

    if (!HoldsArray(type) || !value) {
        WarnOnce(base, command, NotArray(base, "elem", type, value));
        SetInt0(base, result);
    } else if (!InRange(base, value, index)) {
        WarnOnce(base, command, "elem of index " + std::to_string(index) + ", outside the array");
        SetInt0(base, result);
    } else {
        // DataNode(const DataNode&) from the array's node
        ctx.r3.u64 = result;
        ctx.r4.u64 = Load32(base, value + kDataArray_Nodes) + static_cast<uint32_t>(index) * sizeof(band3::DataNode);
        DataNode__ct_8274A9D0(ctx, base);
    }
    ctx.r1.u32 = r1;
    ctx.r3.u64 = result;
}

// DataSetElem(DataNode* result, DataArray* command): {set_elem $array $i $value}
extern "C" REX_FUNC(DataSetElem) {
    const uint32_t result = ctx.r3.u32;
    const uint32_t command = ctx.r4.u32;
    const uint32_t nodes = Load32(base, command + kDataArray_Nodes);
    const uint32_t r1 = ctx.r1.u32;
    ctx.r1.u32 = r1 - kFrame;
    Store32(base, ctx.r1.u32, r1);

    // the array, the index, then the value, in the game's order
    ctx.r3.u64 = nodes + 1 * sizeof(band3::DataNode);
    DataNode__Evaluate(ctx, base);
    const uint32_t value = Load32(base, ctx.r3.u32);
    const uint32_t type = Load32(base, ctx.r3.u32 + 4);
    if (!HoldsArray(type) || !value) {
        WarnOnce(base, command, NotArray(base, "set_elem", type, value));
        SetInt0(base, result);
    } else {
        ctx.r3.u64 = nodes + 2 * sizeof(band3::DataNode);
        DataNode__Int(ctx, base);
        const int32_t index = ctx.r3.s32;
        if (!InRange(base, value, index)) {
            WarnOnce(base, command, "set_elem of index " + std::to_string(index) + ", outside the array");
            SetInt0(base, result);
        } else {
            ctx.r3.u64 = nodes + 3 * sizeof(band3::DataNode);
            DataNode__Evaluate(ctx, base);
            // the array's node = the value, and the result a copy of it
            ctx.r4.u64 = ctx.r3.u64;
            ctx.r3.u64 = Load32(base, value + kDataArray_Nodes) + static_cast<uint32_t>(index) * sizeof(band3::DataNode);
            DataNode__op_assign(ctx, base);
            ctx.r4.u64 = ctx.r3.u64;
            ctx.r3.u64 = result;
            DataNode__ct_8274A9D0(ctx, base);
        }
    }
    ctx.r1.u32 = r1;
    ctx.r3.u64 = result;
}

// DataSet(DataNode* result, DataArray* command): {set $var $value}, or a
// property; anything else is written to as though it held a variable's pointer
extern "C" REX_FUNC(DataSet) {
    const uint32_t command = ctx.r4.u32;
    const uint32_t target = Load32(base, command + kDataArray_Nodes) + 1 * sizeof(band3::DataNode);
    const uint32_t type = Load32(base, target + 4);
    if (type != band3::kDataVar && type != band3::kDataProperty) {
        WarnOnce(base, command, "set of a node of type " + std::to_string(type) + ", which isn't a variable or property");
        SetInt0(base, ctx.r3.u32);
        return;
    }
    __imp__DataSet(ctx, base);
}
