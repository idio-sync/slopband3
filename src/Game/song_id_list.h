#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace band3 {

// Song IDs as RockCentral::SyncAvailableSongs sends them: each as "%d", joined
// with commas. src/Hooks/song_sync.cpp says why band3 makes the list itself.
std::string JoinSongIds(const std::vector<int32_t>& ids);

}  // namespace band3
