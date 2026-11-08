#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

// Steam Input's virtual pads on Linux (steam_pads.h says why): band3 has SDL
// read the controllers Steam hides, and leaves out the Steam pads that copy
// them. Only when Steam launched band3 with its pads on Linux, and
// steam_input_direct is on; nothing changes anywhere else.

namespace band3::input {

// Before SDL looks for gamepads: shows SDL the controllers Steam hides, when
// Steam's pads are in use. Once per run.
void PrepareSteamInput();

// whether band3 reads controllers past Steam's pads (PrepareSteamInput did)
bool SteamInputDirect();

// Starts watching the Steam pads' input, which calls `changed` (on its own
// thread, holding nothing) when a pad turns out to copy a controller or not.
void StartSteamPadWatch(void (*changed)());

// What's known of the Steam pad with this GUID (as SDL_GUIDToString writes
// it), while it's connected; nullopt for any other device, or when band3
// doesn't read past Steam's pads.
struct SteamPad {
    // it copies a controller SDL reads itself, so it's left out
    bool copy = false;
    // the controller Steam says it has, as SDL reports it
    uint16_t vendor = 0;
    uint16_t product = 0;
};
std::optional<SteamPad> SteamPadFor(std::string_view guid);

// the ids SDL reports for a Steam pad's controller, whether or not band3
// reads past Steam's pads: for telling the Deck's own controls (whose pad
// Steam names "#SettingsController_SteamController") by their USB ids
std::optional<std::pair<uint16_t, uint16_t>> SteamPadIds(std::string_view guid);

}
