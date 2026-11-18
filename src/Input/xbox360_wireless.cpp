#include "xbox360_wireless.h"

namespace band3::input::w360 {

namespace {

constexpr uint16_t kGuide = 0x0400;

int16_t Le16(const uint8_t* p) { return static_cast<int16_t>(p[0] | (p[1] << 8)); }

}

Packet Parse(std::span<const uint8_t> d) {
    Packet packet;
    // 08 80: a controller is there; 08 00: it went away
    if (d.size() == 2 && (d[0] & 0x08)) {
        packet.kind = PacketKind::kPresence;
        packet.connected = (d[1] & 0x80) != 0;
        return packet;
    }
    if (d.size() >= 26 && d[0] == 0x00 && d[1] == 0x0f && d[2] == 0x00 && d[3] == 0xf0) {
        packet.kind = PacketKind::kAnnouncement;
        packet.subtype = d[25];
        packet.serial = static_cast<uint32_t>(d[10]) << 24 | static_cast<uint32_t>(d[11]) << 16 |
                        static_cast<uint32_t>(d[12]) << 8 | d[13];
        return packet;
    }
    // 00 01 00 f0, then the report a wired 360 controller sends (00 13 ...)
    if (d.size() >= 18 && d[0] == 0x00 && (d[1] & 0x01) && d[3] == 0xf0 && d[5] == 0x13) {
        const uint8_t* r = d.data() + 4;
        packet.kind = PacketKind::kInput;
        packet.state.buttons = static_cast<uint16_t>((r[2] | (r[3] << 8)) & ~kGuide);
        packet.state.left_trigger = r[4];
        packet.state.right_trigger = r[5];
        packet.state.thumb_lx = Le16(r + 6);
        packet.state.thumb_ly = Le16(r + 8);
        packet.state.thumb_rx = Le16(r + 10);
        packet.state.thumb_ry = Le16(r + 12);
        return packet;
    }
    return packet;
}

Command Inquiry() { return {0x08, 0x00, 0x0f, 0xc0}; }

Command Light(int quadrant) {
    const int q = quadrant < 1 ? 1 : quadrant > 4 ? 4 : quadrant;
    return {0x00, 0x00, 0x08, static_cast<uint8_t>(0x40 + 1 + q)};
}

Command Rumble(uint8_t strong, uint8_t weak) {
    return {0x00, 0x01, 0x0f, 0xc0, 0x00, strong, weak};
}

Command PowerOff() { return {0x00, 0x00, 0x08, 0xc0}; }

Caps360 CapsFor(uint8_t subtype) {
    Caps360 caps;
    switch (subtype) {
    case kSubtypeGuitar:
    case kSubtypeGuitarAlternate:
    case kSubtypeGuitarBass:
        caps = GuitarCaps(true);
        break;
    case kSubtypeDrums:
        caps = DrumCaps(true);
        break;
    case kSubtypeKeytar:
        caps = KeysCaps();
        break;
    default:
        // a gamepad, wireless, with everything a 360 controller has
        caps.flags = 0x0002;
        caps.gamepad.buttons = 0xF3FF;
        caps.gamepad.left_trigger = 0xFF;
        caps.gamepad.right_trigger = 0xFF;
        caps.gamepad.thumb_lx = static_cast<int16_t>(0xFFC0);
        caps.gamepad.thumb_ly = static_cast<int16_t>(0xFFC0);
        caps.gamepad.thumb_rx = static_cast<int16_t>(0xFFC0);
        caps.gamepad.thumb_ry = static_cast<int16_t>(0xFFC0);
        break;
    }
    caps.sub_type = subtype == 0 ? kSubtypeGamepad : subtype;
    return caps;
}

std::string NameFor(uint8_t subtype) {
    switch (subtype) {
    case 0:
    case kSubtypeGamepad: return "Xbox 360 Wireless Controller";
    case kSubtypeGuitar:
    case kSubtypeGuitarAlternate: return "Xbox 360 Wireless Guitar";
    case kSubtypeGuitarBass: return "Xbox 360 Wireless Bass";
    case kSubtypeDrums: return "Xbox 360 Wireless Drum Kit";
    case kSubtypeKeytar: return "Xbox 360 Wireless Keytar";
    default: return "Xbox 360 Wireless Controller (type " + std::to_string(subtype) + ")";
    }
}

}
