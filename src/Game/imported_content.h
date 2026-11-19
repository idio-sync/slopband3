#pragma once
// What Rock Band 1/2 content is in the game folders, for the settings that use
// it: a line under their sections saying what's there, or that without it they
// play Rock Band 3's (SettingsModel::SectionNote). The game itself checks each
// file as it goes (imported_venues, imported_movies, classic_sounds); this reads
// the same files from disk, so the launcher can say it before the game runs.

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace band3::imported_content {

struct Found {
    int rb1_venues = 0;
    int rb2_venues = 0;
    int theaters = 0;
    // intro and end credits movies, each game's (videos/rb1, videos/rb2)
    int rb1_movies = 0;
    int rb2_movies = 0;
    bool classic_sounds = false;
};

// Reads the game folders (the user data's game folder and the game data), the
// first that has a file winning, as the game's own mount does
Found Scan(std::span<const std::filesystem::path> folders);

// The note for a section with such settings (Gameplay's Venue, Videos' Game movies,
// Audio's Sounds), or nothing for another section
std::optional<std::string> Note(std::string_view section, const Found& found);

}  // namespace band3::imported_content
