#pragma once
// band3's player rules on rexglue 0.11 (Milestone E): which controllers each of
// the game's four players reads, as v0.10's player assignment had them
// (src/Input/player_slots.h): a pad keeps its player while connected and a new
// one takes the lowest free player; a virtual instrument has its own player;
// SDL's copy of a HID instrument, a Stage Kit, a controller left out
// (left_out_controllers) and, beside another controller, a Steam Deck's own
// controls (leave_out_deck_controls) feed none; Swap to User moves controllers
// between players (Remap). The seat driver (seat_driver.h) lists a device per
// player from it. The keyboard isn't a source: v0.11's input system feeds it
// to player 1 itself. Not thread-safe: the seat driver holds its lock.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Input/input_device.h"
#include "src/Input/player_slots.h"

namespace band3::input {

// one device a seat driver's source lists
struct SeatSource {
    uint64_t key = 0;  // unique across the seat driver's sources
    std::string name;
    // band3's devices' own; SDL's pads have SdlPadGuid's (v0.11 gives no SDL GUID)
    std::string guid;
    // USB ids, where known (SDL's pads): a v0.10 left_out_controllers entry
    // with SDL's GUID matches by them
    uint16_t vendor = 0;
    uint16_t product = 0;
    DeviceKind kind = DeviceKind::kPad;
    int virtual_player = 0;  // 1-4 for a virtual instrument
    bool skipped = false;    // SDL's copy of a HID instrument, a Stage Kit
    bool deck = false;       // a Steam Deck's own controls (IsSteamDeckControls)
    // a Steam Input pad that copies a controller SDL reads itself
    // (steam_input.h): it feeds none, as if it had never connected
    bool steam_copy = false;
};

// what SDL says of one of its gamepads, for finding the one behind a pad the
// SDK lists (v0.11's PadDevice has no SDL id, GUID or release number)
struct SdlGamepadInfo {
    uint32_t id = 0;  // SDL_JoystickID
    std::string name;
    uint16_t vendor = 0;
    uint16_t product = 0;
    std::string serial;
    int player_index = -1;  // the XInput slot on Windows
};
// SDL's gamepad for a pad the SDK lists: the one with its USB ids, serial and
// name, and for a pad on an XInput slot, that player index; nullopt unless
// exactly one fits (two of one model without serials can't be told apart)
std::optional<uint32_t> MatchSdlGamepad(const std::vector<SdlGamepadInfo>& gamepads, std::string_view name,
                                        uint16_t vendor, uint16_t product, std::string_view serial,
                                        int xinput_slot);

// what an SDL pad is, from what v0.11 gives: SDL's subtype for it and, for one
// on an XInput slot, the subtype Windows' XInput reports there (SDL reads a
// Stage Kit as a plain gamepad)
struct SdlPadFacts {
    bool stage_kit = false;  // band3 lights it; no player
    bool deck = false;       // a Steam Deck's own controls
};
// `release`: the device's release number (bcdDevice) where SDL has it, which a
// Santroller in HID mode says it's a Stage Kit in
SdlPadFacts ClassifySdlPad(std::string_view name, uint16_t vendor, uint16_t product, uint8_t sdl_subtype,
                           std::optional<uint8_t> windows_subtype,
                           std::optional<uint16_t> release = std::nullopt);

// an SDL pad's stand-in for a GUID in left_out_controllers' keys: its USB ids
// and, where it has one, its serial (two of one model without serials can't be
// told apart)
std::string SdlPadGuid(uint16_t vendor, uint16_t product, std::string_view serial);

struct SeatOptions {
    std::string left_out;        // left_out_controllers
    bool leave_out_deck = true;  // leave_out_deck_controls
    std::array<bool, kPlayers> reserved{};  // the virtual instruments' players
};

class SeatTable {
public:
    // assigns the players for `sources` (in the order they connected); true if
    // any player's controllers changed
    bool Assign(std::vector<SeatSource> sources, const SeatOptions& options);
    // the game moved controllers between players (XamDeviceRemap): each player
    // takes the controller of the player `remap` names for it, from now on.
    // False, changing nothing, unless `remap` names each player once.
    bool Remap(const PlayerRoute& remap);
    // pads take players afresh at the next Assign (before the game: the others
    // close up over one left out)
    void Forget();
    // the game started: from now on a change to the controllers left out (or
    // the Deck's controls set aside) keeps the others' players; before it,
    // they close up over it (Assign Forgets), as v0.10's player assignment did
    void GameStarted() { game_started_ = true; }
    // the keys of the controllers the game's `player` (0-3) reads
    const std::vector<uint64_t>& Player(uint32_t player) const;
    // the game's `player` (0-3) reads a virtual instrument's seat, and it isn't
    // there now: unplugged for a type change (virtual_instrument.cpp)
    bool AwaitsInstrument(uint32_t player) const;
    // every source, with the player it feeds (1-4, 0 for none) and why not
    std::vector<InputDevice> Devices() const;

private:
    std::vector<SeatSource> sources_;
    SeatOptions options_;
    bool game_started_ = false;
    PlayerRoute route_ = kSameRoute;
    // the player (1-4) each pad had at the last assignment
    std::map<uint64_t, int> seats_;
    std::array<std::vector<uint64_t>, kPlayers> players_;
    std::vector<InputDevice> devices_;
};

}  // namespace band3::input
