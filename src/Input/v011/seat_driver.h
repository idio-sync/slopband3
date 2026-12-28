#pragma once
// band3's input driver on rexglue v0.11 ("band3", alone in hid.drivers), which
// owns every pad (Milestone E): its sources are band3's own devices (the
// LegacyAdapter: virtual instrument, HID and MIDI instruments, the 360 wireless
// adapter) and the SDK's SDL driver, which it creates itself; it lists one
// device per player, a *seat*, backed by the controllers band3's rules give
// that player (seat_table.h). v0.11's input system gives a new device the user
// its PadIdentity::xinput_slot names and keeps a device's user while its id
// stays (rexglue-sdk v0.11.0 src/hid/assignment.cpp), so seat p, id
// kSeatIdBase | (p + 1) with xinput_slot p, is the game's player p, and moving
// controllers between seats (Swap to User) needs no disconnect.

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <rex/hid/input_driver.h>
#include <rex/module.h>

#include "src/Input/input_device.h"
#include "src/Input/player_slots.h"
#include "src/Input/v011/legacy_adapter.h"

namespace band3::input {

class SeatDriver final : public rex::hid::IInputDriver {
public:
    // seat p's device id: kSeatIdBase | (p + 1)
    static constexpr rex::u64 kSeatIdBase = 0xB3B35EA700000000ull;

    // `factory` finds the SDK's SDL driver module; null runs band3's devices alone
    explicit SeatDriver(rex::IInterfaceFactory* factory);
    ~SeatDriver() override;

    // Swap to User (XamDeviceRemap): see SeatTable::Remap
    bool Remap(const PlayerRoute& remap);
    // left_out_controllers or leave_out_deck_controls may have changed: the
    // players again now (before the game the others close up over one left
    // out, in game they keep theirs: GameStarted)
    void FollowSettings();
    // Before the game (the launcher, every frame): restarts band3's HID and
    // MIDI drivers for hid_instruments, midi_drums*, midi_keys* and
    // midi_guitar* as they change, a MIDI one once its settings have settled
    // (driver_follow.h), and hands the running MIDI drums driver the settings
    // it follows as it plays. Nothing once the game has started.
    void FollowDriverSettings();
    // the title launched: the drivers take the settings a last time, then
    // follow no more changes (they apply when band3 restarts, as on v0.10),
    // and changes to the controllers left out keep the others' players from
    // now on (SeatTable::GameStarted)
    void GameStarted();
    // what's known of the sources changed outside their drivers' revisions (a
    // Steam pad found to copy a controller): looked at again now
    void SourcesChanged();
    // SeatTable::AwaitsInstrument, as of the SDK's last read
    bool AwaitsInstrument(uint32_t player) const;
    // every controller, with the player it feeds (PlayerDevices)
    std::vector<InputDevice> Devices() const;
    // one controller by its key (InputDevice::id), as its driver reads it
    std::optional<rex::hid::PadState> ReadSource(uint64_t key);
    std::optional<rex::hid::PadCapabilities> SourceCaps(uint64_t key);
    std::optional<rex::hid::PadInfo> SourceInfo(uint64_t key) const;
    // band3's own devices, for FindBand3Device
    std::optional<LegacyAdapter::Found> FindBand3(const rex::hid::PadInfo& info) const;

    std::string_view GetName() const override { return "band3"; }
    rex::Result<void> Initialize(rex::IDriverContext& context) override;
    void Shutdown() override;
    rex::u64 GetDeviceRevision() const override;
    void EnumerateDevices(std::vector<rex::hid::PadDevice>& out) override;
    rex::Result<rex::hid::PadState> GetDeviceState(rex::hid::PadDeviceID id) override;
    rex::Result<rex::hid::PadCapabilities> GetDeviceCapabilities(rex::hid::PadDeviceID id) override;
    rex::Result<void> SetDeviceVibration(rex::hid::PadDeviceID id,
                                         const rex::hid::PadVibration& vibration) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// runs `fn` with the running seat driver, which stays up until it returns
// (Shutdown waits); false, not running it, while there's none. Not from inside
// the seat driver's own calls.
bool WithSeatDriver(const std::function<void(SeatDriver&)>& fn);

// buttons OR'd, the higher of each trigger, each stick from the first state
// holding it off centre: a player whose seat two controllers back
rex::hid::PadState MergePadStates(const std::vector<rex::hid::PadState>& states);

}  // namespace band3::input
