#pragma once
#include <cstdint>

struct PPCContext;

// fix_gold_star_leak: Rock Band 3 Deluxe's gold star flash made only once per
// track panel (gold_star_guard.cpp)

namespace band3::gold_star_guard {

// For DataArray::Execute's hook (DTAFunctions.cpp), with the command's first
// node's symbol: true when it was {dx_init_gold_flash} and the flash is there
// already, having set the command's value (ctx.r3) itself
bool Skip(PPCContext& ctx, uint8_t* base, uint32_t first_symbol);

}
