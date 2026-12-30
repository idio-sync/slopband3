#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include "instruments.h"
#include "ps3_instruments.h"

// Every instrument band3 reads from its dongle or adapter (see
// hid_instruments.h): the HID ones, and the Xbox One ones read through
// GameInput. Which USB ids are which instrument, what each reports itself as
// to RB3, and how its reports are translated.

namespace band3::input {

enum class HidInstrumentType {
    kPs3Guitar,     // PS3 and Wii guitars
    kPs3GuitarHeroGuitar,  // PS3 and World Tour PC ones, and CRKD guitars in PS3 mode
    kPs3DrumsRb1,   // RB1 PS3 and Wii kits: no pad/cymbal flags, no velocity
    kPs3Drums,      // RB2-and-later PS3 and Wii kits, the MIDI Pro Adapter in drum mode
    kPs3Keys,       // the PS3 and Wii RB3 keyboard, the MIDI Pro Adapter in keys mode
    kPs3Mustang,    // the PS3 and Wii Mustang, the MIDI Pro Adapter in Mustang mode
    kPs3Squier,     // the MIDI Pro Adapter in Squier mode (the Squier has no USB)
    kPs4Guitar,     // PS4 guitars, and the Riffmaster and CRKD SG in PS4 mode
    kPs5Guitar,     // the Riffmaster and CRKD SG in PS5 mode
    kPs4Drums,
    kXboxOneGuitar,  // through GameInput, as are the rest
    kXboxOneDrums,
};

struct KnownHidInstrument {
    uint16_t vendor;
    uint16_t product;
    HidInstrumentType type;
    const char* name;
};

std::span<const KnownHidInstrument> KnownHidInstruments();

// which instrument a HID device is, from its USB ids and release number
std::optional<HidInstrumentType> IdentifyHidInstrument(uint16_t vendor, uint16_t product,
                                                       uint16_t release);

// the Xbox One instruments, which GameInput reads
std::span<const KnownHidInstrument> KnownGipInstruments();

// which instrument an Xbox One device is, from its USB ids
std::optional<HidInstrumentType> IdentifyGipInstrument(uint16_t vendor, uint16_t product);

// either of the above: the HID ids and the Xbox One ids don't overlap
std::optional<HidInstrumentType> IdentifyInstrument(uint16_t vendor, uint16_t product,
                                                    uint16_t release);

// SDL's SDL_GAMECONTROLLER_IGNORE_DEVICES value: `existing` (what was set
// already, kept first) and each of `known`'s USB ids once, as 0xVVVV/0xPPPP
std::string SdlIgnoreList(std::span<const KnownHidInstrument> known, std::string_view existing);

// whether band3's HID driver reads the device with these USB ids itself, when
// it reads the HID dongles (`reading_hid`) and Xbox One instruments through
// GameInput (`reading_gip`): SDL's copy of it is then no player of its own
bool ReadByBand3(uint16_t vendor, uint16_t product, bool reading_hid, bool reading_gip);

// whether the device needs Ps3ProEnableReports before it sends its keys or
// frets: the PS3 keyboards, Pro Guitars and MIDI Pro Adapters in those modes
bool NeedsPs3ProEnable(uint16_t vendor, HidInstrumentType type);

// for the Instrument Lab, e.g. "a PS4 guitar"
const char* HidInstrumentTypeLabel(HidInstrumentType type);

// What the instrument reports itself as to RB3. Rock Band guitars read as
// RB1-style ones, since none of these has the 360's auto-calibration sensors.
Caps360 HidInstrumentCaps(HidInstrumentType type);

// Turns one device's reports into Xbox 360 state; keeps what little state a
// device needs between reports.
class HidInstrumentTranslator {
public:
    explicit HidInstrumentTranslator(HidInstrumentType type) : type_(type) {}

    // a report as read; nullopt if it is too short to be one
    std::optional<Gamepad360> Translate(std::span<const uint8_t> report);

    // ProData's bytes past the XInput state, as of the last report: a
    // keyboard's touchpad; zero for instruments that send none
    const ProExtra& pro_extra() const { return pro_extra_; }

private:
    HidInstrumentType type_;
    Ps3GuitarState ps3_guitar_;
    ProExtra pro_extra_{};
};

}
