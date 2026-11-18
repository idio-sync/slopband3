// input_system.h's player functions over band3's seat driver (seat_driver.h),
// rexglue 0.11 port Milestone E: Swap to User's remap, the controllers left
// out, the device list the settings show, and one device's reads for the
// Instrument Lab. band3's HID and MIDI drivers still start only with band3
// (ApplyInputSettings follows the player settings alone).

#include <optional>
#include <vector>

#include <rex/logging/logger.h>

#include "src/Input/input_system.h"
#include "src/Input/v011/pad_convert.h"
#include "src/Input/v011/seat_driver.h"
#include "src/Input/v011/legacy_adapter.h"
#include "src/Input/xinput_caps.h"
#include "src/Input/xinput_state.h"

namespace band3::input {

bool RemapPlayers(const PlayerRoute& remap) {
    SeatDriver* seats = RunningSeatDriver();
    return seats && seats->Remap(remap);
}

void FollowPlayerSettings() {
    if (SeatDriver* seats = RunningSeatDriver()) seats->FollowSettings();
}

void ApplyInputSettings() { FollowPlayerSettings(); }

// band3 starts with its input as the settings say, and the seat driver's SDL
// driver is the only backend on v0.11
bool InputBackendChanged() { return false; }

std::vector<InputDevice> PlayerDevices() {
    SeatDriver* seats = RunningSeatDriver();
    return seats ? seats->Devices() : std::vector<InputDevice>{};
}

std::optional<Caps360> ReadInputCaps(uint64_t id) {
    SeatDriver* seats = RunningSeatDriver();
    if (!seats) return std::nullopt;
    const auto caps = seats->SourceCaps(id);
    if (!caps) return std::nullopt;
    const Caps360 reported = LoadCaps(ToXCaps(*caps));
    // an SDL drum kit as the game reads it (GameDrumCaps), so the Instrument
    // Lab decodes its cymbals as RB3 will
    if (const auto info = seats->SourceInfo(id); info && info->vendor != LegacyAdapter::kPadVendor) {
        XInputGuidIds ids;
        ids.vendor = info->vendor;
        ids.product = info->product;
        ids.subtype = reported.sub_type;
        if (reported.sub_type == kSubtypeDrums) return WindowsDrumCaps(ids, reported).value_or(reported);
    }
    return reported;
}

std::optional<Gamepad360> ReadInputState(uint64_t id) {
    SeatDriver* seats = RunningSeatDriver();
    if (!seats) return std::nullopt;
    const auto state = seats->ReadSource(id);
    if (!state) return std::nullopt;
    return LoadGamepad(ToXState(*state, 0).gamepad);
}

}  // namespace band3::input
