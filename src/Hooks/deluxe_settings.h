#pragma once
#include <filesystem>

// Rock Band 3 Deluxe's settings that band3's take the place of
// (src/Game/deluxe_settings.h), in the game: deluxe_settings.cpp.

namespace band3::deluxe_settings {

// band3.toml, where the settings carried over from Deluxe's are saved. Call
// once as the game starts, before the UI is set up.
void SetConfigPath(const std::filesystem::path& path);

}  // namespace band3::deluxe_settings
