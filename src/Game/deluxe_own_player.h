#pragma once
#include <cstdint>
#include <string_view>

// Rock Band 3 Deluxe's note callbacks read the global $player where they mean
// their own [player]; this points them at their own, in the parsed script.
// src/Hooks/deluxe_own_player.cpp says why. Pure: guest memory is `base` plus
// big-endian DataArrays and DataNodes (src/Game/DataArray.h, DataNode.h).

namespace band3::deluxe_own_player {

// the game's addresses of what the walk compares against: symbols are their
// strings' addresses (one per name), and a script's $player is a pointer to
// the variable's DataNode
struct Names {
    uint32_t hit = 0;         // the symbol hit
    uint32_t player = 0;      // the symbol player
    uint32_t player_var = 0;  // $player's DataNode
};

struct Result {
    bool hit_handler = false;  // the command has a (hit ...) handler
    int global_player = 0;     // $player nodes in it, before any change
    bool own_player = false;   // which has a [player] to read instead
    int replaced = 0;          // $player nodes now [player]
};

// Deluxe's file whose `new` commands this applies to
bool IsCallbackFile(std::string_view file);

// In `command`, a {new Object <name> ... (hit ...) ...}: every node of the hit
// handler that is $player becomes the handler's own [player] (a property node
// sharing the [player] the handler already has, its array's count raised for
// each). Nothing changes without a hit handler, or one with no [player] to copy.
// Doing it again finds nothing more to change.
Result UseOwnPlayer(uint8_t* base, uint32_t command, const Names& names);

}  // namespace band3::deluxe_own_player
