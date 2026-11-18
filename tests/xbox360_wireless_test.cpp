// Checks the Xbox 360 wireless adapter's protocol (src/Input/xbox360_wireless.cpp)
// against packets captured from a 360 controller and a guitar on a Deck.

#include <doctest/doctest.h>
#include <vector>
#include "src/Input/xbox360_wireless.h"

using namespace band3::input;
using namespace band3::input::w360;

namespace {

Packet ParseBytes(const std::vector<uint8_t>& bytes) { return Parse(bytes); }

// as captured, 29 bytes each
const std::vector<uint8_t> kPadAnnouncement = {
    0x00, 0x0f, 0x00, 0xf0, 0x00, 0xcc, 0xfd, 0x69, 0xdd, 0x30, 0xa0, 0xdd, 0xbc, 0xe0, 0x00,
    0x20, 0x13, 0xe3, 0x20, 0x1d, 0x30, 0x03, 0x40, 0x01, 0x50, 0x01, 0xff, 0xff, 0xff};
const std::vector<uint8_t> kGuitarAnnouncement = {
    0x00, 0x0f, 0x00, 0xf0, 0xf0, 0xcc, 0xfd, 0x69, 0xdd, 0x30, 0x02, 0x68, 0x45, 0xa1, 0x00,
    0x00, 0x13, 0x23, 0x20, 0x1d, 0x30, 0x03, 0x44, 0x30, 0x51, 0x07, 0xff, 0xff, 0xff};
// the pad with A held
const std::vector<uint8_t> kPadInput = {
    0x00, 0x01, 0x00, 0xf0, 0x00, 0x13, 0x00, 0x10, 0x00, 0x00, 0xc5, 0xf1, 0x98, 0x08, 0x29,
    0x0a, 0x74, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
// the guitar at rest: whammy released, tilted a little
const std::vector<uint8_t> kGuitarInput = {
    0x00, 0x01, 0x00, 0xf0, 0x00, 0x13, 0x00, 0x00, 0x0e, 0x77, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0xe1, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

}

TEST_CASE("a controller's announcement says which it is") {
    const Packet pad = ParseBytes(kPadAnnouncement);
    CHECK(pad.kind == PacketKind::kAnnouncement);
    CHECK(pad.subtype == kSubtypeGamepad);
    CHECK(pad.serial == 0xa0ddbce0);

    const Packet guitar = ParseBytes(kGuitarAnnouncement);
    CHECK(guitar.kind == PacketKind::kAnnouncement);
    CHECK(guitar.subtype == kSubtypeGuitarAlternate);
    CHECK(guitar.serial == 0x026845a1);
}

TEST_CASE("presence: a controller connects and goes away") {
    const Packet on = ParseBytes({0x08, 0x80});
    CHECK(on.kind == PacketKind::kPresence);
    CHECK(on.connected);
    const Packet off = ParseBytes({0x08, 0x00});
    CHECK(off.kind == PacketKind::kPresence);
    CHECK_FALSE(off.connected);
}

TEST_CASE("input reads as the XInput state") {
    const Packet pad = ParseBytes(kPadInput);
    REQUIRE(pad.kind == PacketKind::kInput);
    CHECK(pad.state.buttons == xbox::kButtonA);
    CHECK(pad.state.thumb_lx == static_cast<int16_t>(0xf1c5));
    CHECK(pad.state.thumb_ly == 0x0898);
    CHECK(pad.state.thumb_rx == 0x0a29);
    CHECK(pad.state.thumb_ry == 0x0274);

    const Packet guitar = ParseBytes(kGuitarInput);
    REQUIRE(guitar.kind == PacketKind::kInput);
    CHECK(guitar.state.buttons == 0);
    CHECK(guitar.state.left_trigger == 0x0e);
    CHECK(guitar.state.right_trigger == 0x77);
    CHECK(guitar.state.thumb_rx == -32768);  // whammy released
    CHECK(guitar.state.thumb_ry == 0x2ce1);
    // as band3 reads a guitar
    CHECK(DecodeGuitar(guitar.state).whammy == doctest::Approx(0.0f));
}

TEST_CASE("the guide button is left out, as XInput does") {
    std::vector<uint8_t> bytes = kPadInput;
    bytes[7] = 0x04;  // guide
    CHECK(ParseBytes(bytes).state.buttons == 0);
}

TEST_CASE("status packets and short reads are nothing") {
    std::vector<uint8_t> status(29, 0);
    status[3] = 0xf0;
    CHECK(ParseBytes(status).kind == PacketKind::kOther);
    CHECK(ParseBytes({0x00, 0xf8, 0x02, 0x00}).kind == PacketKind::kOther);
    CHECK(ParseBytes({}).kind == PacketKind::kOther);
    CHECK(ParseBytes({0x00, 0x01, 0x00, 0xf0}).kind == PacketKind::kOther);
}

TEST_CASE("commands are xpad's") {
    CHECK(Inquiry() == Command{0x08, 0x00, 0x0f, 0xc0});
    CHECK(Light(1) == Command{0x00, 0x00, 0x08, 0x42});
    CHECK(Light(4) == Command{0x00, 0x00, 0x08, 0x45});
    CHECK(Rumble(0x80, 0x40) == Command{0x00, 0x01, 0x0f, 0xc0, 0x00, 0x80, 0x40});
    CHECK(PowerOff() == Command{0x00, 0x00, 0x08, 0xc0});
}

TEST_CASE("capabilities keep the controller's own type") {
    CHECK(CapsFor(kSubtypeGamepad).sub_type == kSubtypeGamepad);
    CHECK(CapsFor(0).sub_type == kSubtypeGamepad);
    CHECK(CapsFor(kSubtypeGuitar) == GuitarCaps(true));
    Caps360 alternate = GuitarCaps(true);
    alternate.sub_type = kSubtypeGuitarAlternate;
    CHECK(CapsFor(kSubtypeGuitarAlternate) == alternate);
    CHECK(CapsFor(kSubtypeDrums) == DrumCaps(true));
    CHECK(CapsFor(kSubtypeKeytar) == KeysCaps());
    CHECK(IsRb3InstrumentSubtype(CapsFor(kSubtypeDrums).sub_type));
    CHECK_FALSE(IsRb3InstrumentSubtype(CapsFor(kSubtypeGamepad).sub_type));
}

TEST_CASE("names say what it is") {
    CHECK(NameFor(kSubtypeGamepad) == "Xbox 360 Wireless Controller");
    CHECK(NameFor(kSubtypeGuitarAlternate) == "Xbox 360 Wireless Guitar");
    CHECK(NameFor(kSubtypeDrums) == "Xbox 360 Wireless Drum Kit");
    CHECK(NameFor(42) == "Xbox 360 Wireless Controller (type 42)");
}
