#pragma once
#include <cstdint>

// The memory a save of the song cache takes (song_cache_memory.cpp).

namespace band3::song_cache {

// the buffer a CacheXbox was given to write, to pass to FreeSaveBuffer once
// it's written
uint32_t WriteBuffer(uint8_t* base, uint32_t cache);

// frees the buffer a save of the song cache took; nothing for any other
void FreeSaveBuffer(uint32_t buffer);

}
