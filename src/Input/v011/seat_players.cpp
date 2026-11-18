// input_system.h's player functions over band3's seat driver (seat_driver.h),
// rexglue 0.11 port Milestone E: Swap to User's remap, the controllers left
// out, the device list the settings show, and one device's reads for the
// Instrument Lab. ApplyInputSettings also restarts band3's HID and MIDI
// drivers for the launcher's settings (SeatDriver::FollowDriverSettings). Each
// call holds the seat driver up while it runs (WithSeatDriver).

#include <optional>
#include <vector>

#include "src/Input/input_system.h"
#include "src/Input/v011/legacy_adapter.h"
#include "src/Input/v011/pad_convert.h"
#include "src/Input/v011/seat_driver.h"
#include "src/Input/xinput_caps.h"
#include "src/Input/xinput_state.h"

namespace band3::input {

bool RemapPlayers(const PlayerRoute& remap) {
    bool moved = false;
    WithSeatDriver([&](SeatDriver& seats) { moved = seats.Remap(remap); });
    return moved;
}

void FollowPlayerSettings() {
    WithSeatDriver([](SeatDriver& seats) { seats.FollowSettings(); });
}

void ApplyInputSettings() {
    WithSeatDriver([](SeatDriver& seats) {
        seats.FollowDriverSettings();
        seats.FollowSettings();
    });
}

void GameStarted() {
    WithSeatDriver([](SeatDriver& seats) { seats.GameStarted(); });
}

// band3 starts with its input as the settings say, and the seat driver's SDL
// driver is the only backend on v0.11
bool InputBackendChanged() { return false; }

std::vector<InputDevice> PlayerDevices() {
    std::vector<InputDevice> devices;
    WithSeatDriver([&](SeatDriver& seats) { devices = seats.Devices(); });
    return devices;
}

std::optional<Caps360> ReadInputCaps(uint64_t id) {
    std::optional<rex::hid::PadCapabilities> caps;
    std::optional<rex::hid::PadInfo> info;
    WithSeatDriver([&](SeatDriver& seats) {
        caps = seats.SourceCaps(id);
        info = seats.SourceInfo(id);
    });
    if (!caps) return std::nullopt;
    const Caps360 reported = LoadCaps(ToXCaps(*caps));
    // an SDL drum kit as the game reads it (GameDrumCaps), so the Instrument
    // Lab decodes its cymbals as RB3 will
    if (info && info->vendor != LegacyAdapter::kPadVendor && reported.sub_type == kSubtypeDrums) {
        XInputGuidIds ids;
        ids.vendor = info->vendor;
        ids.product = info->product;
        ids.subtype = reported.sub_type;
        return WindowsDrumCaps(ids, reported).value_or(reported);
    }
    return reported;
}

std::optional<Gamepad360> ReadInputState(uint64_t id) {
    std::optional<rex::hid::PadState> state;
    WithSeatDriver([&](SeatDriver& seats) { state = seats.ReadSource(id); });
    if (!state) return std::nullopt;
    return LoadGamepad(ToXState(*state, 0).gamepad);
}

}  // namespace band3::input
