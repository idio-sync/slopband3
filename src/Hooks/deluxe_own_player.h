#pragma once
#include <cstdint>

struct PPCContext;

namespace band3::deluxe_own_player {

// From DTAFunctions.cpp's DataArray::Execute hook, for a command whose first
// node is a symbol (`first_symbol`), before it runs: Deluxe's note callbacks,
// as they're made, read their own player (deluxe_own_player.cpp says why)
void BeforeCommand(PPCContext& ctx, uint8_t* base, uint32_t first_symbol, uint32_t command);

}  // namespace band3::deluxe_own_player
