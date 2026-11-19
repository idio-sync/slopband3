#pragma once
#include <string>
#include <vector>

namespace band3 {

// the custom characters added to the game's prefabs (custom_characters.cpp)
std::vector<std::string> CustomCharacters();

// the name shown for a classic character's prefab (classic_characters_model.h),
// or null for another; the text lasts
const char* ClassicCharacterName(const char* prefab);

}
