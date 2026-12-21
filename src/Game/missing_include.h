#pragma once
#include <string>
#include <string_view>

// What band3 tells the player when the game can't read a data file another
// one includes (src/Hooks/missing_include.cpp), in place of the crash the game
// would have: the game reads the size of the array it didn't get.

namespace band3::missing_include {

// `included`: the file the game couldn't read, as it named it; `including`:
// the file whose load included it, empty if unknown; `game_data`: the game
// data folder, empty if unset
std::string Message(std::string_view included, std::string_view including, std::string_view game_data);

}  // namespace band3::missing_include
