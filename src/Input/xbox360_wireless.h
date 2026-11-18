#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include "instruments.h"

// The Xbox 360 wireless adapter's protocol, kept apart from USB so it can be
// unit tested; xbox360_wireless_driver.cpp reads the adapter with it.
//
// The adapter has four channels, one per controller (the ring light's
// quadrant), each an interface of its own: 2n, with interrupt endpoints
// 0x81 + 2n in and 0x01 + 2n out. Linux's xpad driver reads them, but
// throws away the one thing band3 needs: the 29-byte announcement a
// controller sends as it connects, whose byte 25 is its XInput subtype. Seen
// on a Deck (2026-11-07): 01 from a 360 controller, 07 from a guitar.
// Without it a guitar or drum kit on the adapter reads as a gamepad, and so
// plays as controller_type.

namespace band3::input::w360 {

enum class PacketKind {
    kOther,         // status and the like, which band3 has no use for
    kPresence,      // a controller connected to the channel, or went away
    kAnnouncement,  // which controller it is
    kInput,         // its state
};

struct Packet {
    PacketKind kind = PacketKind::kOther;
    // kPresence
    bool connected = false;
    // kAnnouncement: the XInput subtype, and the controller's serial number
    uint8_t subtype = 0;
    uint32_t serial = 0;
    // kInput: as an XInput state (the guide button left out, as XInput does)
    Gamepad360 state;
};

Packet Parse(std::span<const uint8_t> data);

// What band3 sends a channel: 12 bytes each.
using Command = std::array<uint8_t, 12>;
// asks whether a controller is there; one that is answers with its presence
// and its announcement, as when it connects
Command Inquiry();
// the ring light: quadrant 1-4 flashes, then stays lit (xpad's choice)
Command Light(int quadrant);
Command Rumble(uint8_t strong, uint8_t weak);
// turns the controller off, as the guide button's menu does (xpad's
// xpad360w_poweroff_controller); the channel then says it went away
Command PowerOff();

// the capabilities band3 reports for a controller with this subtype: band3's
// own for each instrument (instruments.h), with the subtype kept
Caps360 CapsFor(uint8_t subtype);

// "Xbox 360 Wireless Guitar" and the like
std::string NameFor(uint8_t subtype);

}
