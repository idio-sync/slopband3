#pragma once
#include <cstdint>
#include <string>

// The game's live heap blocks by the code that allocated them, for finding what
// grows over a long session. Off unless BAND3_HEAP_TRACK=1 (heap_track.cpp).

namespace band3::heap_track {

bool Enabled();

// the live blocks grouped by heap and caller, to logs/heap_track-<n>-<when>.csv;
// the file's path, or empty when tracking is off
std::string Dump(uint8_t* base, const char* when);

// While a script command runs (DTAFunctions.cpp's DataArray::Execute hook),
// what it allocates is tagged with its file and line; nested commands tag
// with the innermost. Does nothing when tracking is off.
class ScriptScope {
public:
    ScriptScope(uint8_t* base, uint32_t command);
    ~ScriptScope();
    ScriptScope(const ScriptScope&) = delete;
    ScriptScope& operator=(const ScriptScope&) = delete;

private:
    bool active_ = false;
    uint32_t outer_file_ = 0;
    uint32_t outer_line_ = 0;
};

}
