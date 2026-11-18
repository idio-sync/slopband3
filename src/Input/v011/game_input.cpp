// A player's pad as band3's hooks read it, over rexglue v0.11's input system
// (rex::hid::IInputSystem): what v0.10's input system (src/Input/input_system.cpp,
// left out of the port's build) answered for the pro instruments
// (Hooks/pro_instruments.cpp), the capabilities read (Hooks/input_lock.cpp) and
// the overshell's power-off (Hooks/overshell_power_off.cpp). v0.11 assigns the
// players; which device a player holds comes from its PadInfo, which names
// band3's own devices (LegacyAdapter::kPadVendor) and gives the USB ids of the
// rest.

#include <array>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <rex/hid/input_system.h>
#include <rex/input/input_system.h>
#include <rex/logging/logger.h>
#include <rex/module.h>

#include "src/Input/guitar_type.h"
#include "src/Input/hid_instruments.h"
#include "src/Input/input_system.h"
#include "src/Input/midi_drums_driver.h"
#include "src/Input/midi_guitar_driver.h"
#include "src/Input/midi_keys_driver.h"
#include "src/Input/v011/band3_input_driver.h"
#include "src/Input/v011/pad_convert.h"
#include "src/Input/virtual_instrument.h"
#include "src/Input/xinput_caps.h"
#include "src/settings.h"

namespace {

rex::hid::IInputSystem* Hid() { return REX_INTERFACE(rex::hid::IInputSystem); }

using band3::input::DeviceKind;

// as v0.10's input system named its devices (input_system.cpp's KindOf), less
// what v0.11 never hands band3: SDL's copies and Stage Kits are SDL's pads
DeviceKind KindOf(const rex::input::DeviceInfo& device) {
  if (band3::input::VirtualInstrumentPlayer(device)) return DeviceKind::kVirtual;
  if (band3::input::IsHidInstrument(device)) return DeviceKind::kHidInstrument;
  if (band3::input::IsMidiDrums(device)) return DeviceKind::kMidiDrums;
  if (band3::input::IsMidiKeys(device)) return DeviceKind::kMidiKeys;
  if (band3::input::IsMidiGuitar(device)) return DeviceKind::kMidiGuitar;
  if (device.synthetic) return DeviceKind::kSynthetic;
  return DeviceKind::kPad;
}

// the pad `user` (0-3) holds, if any
std::optional<band3::input::InputDevice> PlayerDevice(rex::hid::IInputSystem& hid, uint32_t user) {
  const auto info = hid.GetPadInfo(user);
  if (!info) return std::nullopt;
  band3::input::InputDevice device;
  device.player = int(user) + 1;
  if (const auto found = band3::input::FindBand3Device(*info)) {
    device.id = uint64_t(found->info.id);
    device.name = found->info.name;
    device.guid = found->info.guid;
    device.kind = KindOf(found->info);
    return device;
  }
  char name[32];
  std::snprintf(name, sizeof(name), "controller %04X:%04X", info->vendor, info->product);
  device.name = name;
  device.kind = DeviceKind::kPad;
  return device;
}

}  // namespace

namespace rex::input {

X_RESULT InputSystem::GetCapabilities(uint32_t user, uint32_t, X_INPUT_CAPABILITIES* out) {
  rex::hid::IInputSystem* hid = Hid();
  if (!hid || !out) return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  const auto caps = hid->GetCapabilities(user);
  if (!caps) return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  *out = band3::input::ToXCaps(*caps);
  return kernel::X_ERROR_SUCCESS;
}

X_RESULT InputSystem::GetState(uint32_t user, X_INPUT_STATE* out) {
  rex::hid::IInputSystem* hid = Hid();
  if (!hid || !out) return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  const auto reading = hid->GetState(user);
  if (!reading) return kernel::X_ERROR_DEVICE_NOT_CONNECTED;
  *out = band3::input::ToXState(reading->state, reading->packet);
  return kernel::X_ERROR_SUCCESS;
}

void InputSystem::AddUIInputBlocker() {
  if (rex::hid::IInputSystem* hid = Hid()) hid->AcquireUIBlock();
}

void InputSystem::RemoveUIInputBlocker() {
  if (rex::hid::IInputSystem* hid = Hid()) hid->ReleaseUIBlock();
}

}  // namespace rex::input

namespace band3::input {

rex::input::InputSystem* GameInputSystem() {
  static rex::input::InputSystem system;
  return Hid() ? &system : nullptr;
}

std::vector<InputDevice> PlayerDevices() {
  std::vector<InputDevice> devices;
  rex::hid::IInputSystem* hid = Hid();
  if (!hid) return devices;
  for (uint32_t user = 0; user < rex::hid::IInputSystem::kMaxUsers; user++) {
    if (auto device = PlayerDevice(*hid, user)) devices.push_back(std::move(*device));
  }
  return devices;
}

uint8_t GameGuitarSubtype(uint32_t user, uint8_t reported) {
  if (!IsGuitarSubtype(reported)) return reported;
  const GuitarType type =
      ParseGuitarType(settings::Startup().guitar_type).value_or(GuitarType::kAuto);

  // the subtype of the player's own guitar, where its GUID keeps it (band3's
  // devices; v0.11's SDL pads come without one)
  std::optional<uint8_t> native;
  std::string name;
  if (rex::hid::IInputSystem* hid = Hid()) {
    if (const auto device = PlayerDevice(*hid, user)) {
      name = device->name;
      const auto subtype = XInputSubtypeFromGuid(device->guid);
      if (subtype && IsGuitarSubtype(*subtype)) native = subtype;
    }
  }

  const uint8_t played = GuitarSubtypeFor(type, reported, native);
  // the game reads a player's type when it connects, so once per change
  static std::mutex logged_mutex;
  static std::array<int, rex::hid::IInputSystem::kMaxUsers> logged{-1, -1, -1, -1};
  std::lock_guard<std::mutex> lock(logged_mutex);
  if (user < logged.size() && logged[user] != played) {
    logged[user] = played;
    REXLOG_INFO("Input: player {}'s guitar{} reports type {}{}; plays as a {} guitar ({}), "
                "from guitar_type = {}",
                user + 1, name.empty() ? "" : " (" + name + ")", reported,
                native ? ", its own " + std::to_string(*native) : std::string(),
                played == kSubtypeGuitarAlternate ? "Guitar Hero" : "Rock Band", played,
                settings::Startup().guitar_type);
  }
  return played;
}

std::optional<Caps360> GameDrumCaps(uint32_t user, const Caps360& reported) {
  if (reported.sub_type != kSubtypeDrums) return std::nullopt;
  rex::hid::IInputSystem* hid = Hid();
  if (!hid) return std::nullopt;
  const auto info = hid->GetPadInfo(user);
  // band3's own kits report their own capabilities
  if (!info || info->vendor == LegacyAdapter::kPadVendor) return std::nullopt;
  XInputGuidIds ids;
  ids.vendor = info->vendor;
  ids.product = info->product;
  ids.subtype = reported.sub_type;
  return WindowsDrumCaps(ids, reported);
}

}  // namespace band3::input
