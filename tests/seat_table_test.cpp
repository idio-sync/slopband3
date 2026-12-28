// Checks band3's player rules on rexglue 0.11 (src/Input/v011/seat_table.h):
// which controllers each of the game's players reads, as v0.10's player
// assignment had them (player_slots.h's rules over the seat driver's sources).

#include <doctest/doctest.h>

#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "src/Input/v011/seat_table.h"

using namespace band3::input;

namespace {

SeatSource Pad(uint64_t key, std::string name = "") {
    SeatSource s;
    s.key = key;
    s.name = name.empty() ? "pad " + std::to_string(key) : name;
    return s;
}

using Keys = std::vector<uint64_t>;

int PlayerOf(const SeatTable& table, uint64_t key) {
    for (const InputDevice& d : table.Devices()) {
        if (d.id == key) return d.player;
    }
    return -1;
}

}  // namespace

TEST_CASE("a pad keeps its player when another connects") {
    SeatTable table;
    table.Assign({Pad(1)}, {});
    table.Assign({Pad(2), Pad(1)}, {});
    CHECK(table.Player(0) == Keys{1});
    CHECK(table.Player(1) == Keys{2});
}

TEST_CASE("a pad that comes back takes the lowest free player") {
    SeatTable table;
    table.Assign({Pad(1), Pad(2)}, {});
    CHECK(table.Player(0) == Keys{1});
    CHECK(table.Player(1) == Keys{2});
    table.Assign({Pad(2)}, {});
    CHECK(table.Player(0).empty());
    CHECK(table.Player(1) == Keys{2});
    table.Assign({Pad(2), Pad(3)}, {});
    CHECK(table.Player(0) == Keys{3});
    CHECK(table.Player(1) == Keys{2});
}

TEST_CASE("a controller left out feeds no player") {
    SeatTable table;
    const SeatSource a = Pad(1, "Guitar"), b = Pad(2, "Drums");
    table.Assign({a, b}, {});
    SeatOptions options;
    options.left_out = LeftOutKey(a.name, a.guid);
    // in game the others keep their players
    table.GameStarted();
    table.Assign({a, b}, options);
    CHECK(table.Player(0).empty());
    CHECK(table.Player(1) == Keys{2});
    for (const InputDevice& d : table.Devices()) {
        if (d.id == 1) {
            CHECK(d.left_out);
            CHECK(d.player == 0);
        }
    }
    // assigned afresh (before the game), the others close up
    table.Forget();
    table.Assign({a, b}, options);
    CHECK(table.Player(0) == Keys{2});
}

// v0.10's rule (input_system.cpp's FollowPlayerSettings): a controller left
// out before the game (the launcher's settings) and the others close up, as if
// it had never connected; in game they keep their players
TEST_CASE("before the game, the others close up over a controller left out") {
    SeatTable table;
    const SeatSource a = Pad(1, "Guitar"), b = Pad(2, "Drums"), c = Pad(3, "Keys");
    table.Assign({a, b, c}, {});
    SeatOptions options;
    options.left_out = LeftOutKey(a.name, a.guid);
    table.Assign({a, b, c}, options);
    CHECK(table.Player(0) == Keys{2});
    CHECK(table.Player(1) == Keys{3});
    CHECK(table.Player(2).empty());
    // nothing changed: the players stay as they are
    table.Assign({a, b, c}, options);
    CHECK(table.Player(0) == Keys{2});
    CHECK(table.Player(1) == Keys{3});
}

TEST_CASE("in game, the others keep their players over a controller left out") {
    SeatTable table;
    const SeatSource a = Pad(1, "Guitar"), b = Pad(2, "Drums"), c = Pad(3, "Keys");
    table.Assign({a, b, c}, {});
    table.GameStarted();
    SeatOptions options;
    options.left_out = LeftOutKey(a.name, a.guid);
    table.Assign({a, b, c}, options);
    CHECK(table.Player(0).empty());
    CHECK(table.Player(1) == Keys{2});
    CHECK(table.Player(2) == Keys{3});
    // and back in, it takes its player again
    table.Assign({a, b, c}, {});
    CHECK(table.Player(0) == Keys{1});
}

// v0.11 gives no release number, so band3 reads it from SDL (MatchSdlGamepad):
// a Santroller in HID mode reports what it is in its release's high byte
TEST_CASE("a Santroller Stage Kit in HID mode is told by its release number") {
    CHECK(ClassifySdlPad("Santroller", 0x1209, 0x2882, 0x01, std::nullopt, uint16_t(0x0900)).stage_kit);
    CHECK_FALSE(ClassifySdlPad("Santroller", 0x1209, 0x2882, 0x01, std::nullopt, uint16_t(0x0200)).stage_kit);
    CHECK_FALSE(ClassifySdlPad("Santroller", 0x1209, 0x2882, 0x01, std::nullopt, std::nullopt).stage_kit);
}

TEST_CASE("a Steam pad that copies a controller feeds no player, as if it had never connected") {
    SeatTable table;
    SeatSource copy = Pad(1, "Steam Virtual Gamepad");
    copy.steam_copy = true;
    table.Assign({copy, Pad(2, "Guitar")}, {});
    CHECK(table.Player(0) == Keys{2});
    for (const InputDevice& d : table.Devices()) {
        if (d.id == 1) {
            CHECK(d.steam_copy);
            CHECK(d.player == 0);
        }
    }
}

TEST_CASE("SDL's gamepad for one the SDK lists: by USB ids, serial and name, then XInput slot") {
    const std::vector<SdlGamepadInfo> pads = {
        {11, "Xbox 360 Controller", 0x045e, 0x028e, "", 0},
        {12, "Xbox 360 Controller", 0x045e, 0x028e, "", 1},
        {13, "Santroller", 0x1209, 0x2882, "SN1", -1},
        {14, "Rock Band Guitar", 0x1bad, 0x0002, "", -1},
        {15, "Rock Band Guitar", 0x1bad, 0x0002, "", -1},
    };
    CHECK(MatchSdlGamepad(pads, "Santroller", 0x1209, 0x2882, "SN1", -1) == 13u);
    // twins on XInput slots: the slot tells them apart
    CHECK(MatchSdlGamepad(pads, "Xbox 360 Controller", 0x045e, 0x028e, "", 1) == 12u);
    // twins without serials or slots can't be told apart
    CHECK(MatchSdlGamepad(pads, "Rock Band Guitar", 0x1bad, 0x0002, "", -1) == std::nullopt);
    // nothing like it
    CHECK(MatchSdlGamepad(pads, "Drums", 0x1bad, 0x0003, "", -1) == std::nullopt);
}

TEST_CASE("the Deck's own controls play alone, and sit out beside another") {
    SeatSource deck = Pad(1, "Steam Deck");
    deck.deck = true;
    SeatTable alone;
    alone.Assign({deck}, {});
    CHECK(alone.Player(0) == Keys{1});

    SeatTable beside;
    beside.Assign({deck, Pad(2)}, {});
    CHECK(beside.Player(0) == Keys{2});
    for (const InputDevice& d : beside.Devices()) {
        if (d.id == 1) CHECK(d.deck_aside);
    }
    CHECK(PlayerOf(beside, 1) == 0);

    SeatOptions keep;
    keep.leave_out_deck = false;
    SeatTable both;
    both.Assign({deck, Pad(2)}, keep);
    CHECK(both.Player(0) == Keys{1});
    CHECK(both.Player(1) == Keys{2});
}

TEST_CASE("a Stage Kit or SDL's copy of an instrument feeds no player") {
    SeatSource kit = Pad(1, "Stage Kit");
    kit.skipped = true;
    SeatTable table;
    table.Assign({kit, Pad(2)}, {});
    CHECK(table.Player(0) == Keys{2});
    CHECK(PlayerOf(table, 1) == 0);
}

TEST_CASE("a virtual instrument keeps its own player") {
    SeatSource v = Pad(9, "band3 virtual Guitar");
    v.kind = DeviceKind::kVirtual;
    v.virtual_player = 2;
    SeatOptions options;
    options.reserved[1] = true;
    SeatTable table;
    table.Assign({Pad(1), v}, options);
    CHECK(table.Player(1) == Keys{9});
    CHECK(table.Player(0) == Keys{1});
}

TEST_CASE("Swap to User moves controllers, and a bad remap changes nothing") {
    SeatTable table;
    table.Assign({Pad(1), Pad(2)}, {});
    CHECK(table.Remap({1, 0, 2, 3}));
    CHECK(table.Player(0) == Keys{2});
    CHECK(table.Player(1) == Keys{1});
    CHECK_FALSE(table.Remap({0, 0, 2, 3}));
    CHECK(table.Player(0) == Keys{2});
    // the swap holds while a controller unplugs and comes back
    table.Assign({Pad(1)}, {});
    CHECK(table.Player(0).empty());
    CHECK(table.Player(1) == Keys{1});
    table.Assign({Pad(1), Pad(2)}, {});
    CHECK(table.Player(0) == Keys{2});
    CHECK(table.Player(1) == Keys{1});
}

SeatSource Virtual(uint64_t key, int player) {
    SeatSource s = Pad(key, "band3 virtual Guitar");
    s.kind = DeviceKind::kVirtual;
    s.virtual_player = player;
    return s;
}

TEST_CASE("a virtual instrument between types leaves its player waiting for it") {
    SeatTable table;
    SeatOptions options;
    CHECK(table.Assign({}, options) == false);
    CHECK_FALSE(table.AwaitsInstrument(0));  // nobody's seat: the keyboard's
    options.reserved[0] = true;
    table.Assign({Virtual(7, 1)}, options);
    CHECK_FALSE(table.AwaitsInstrument(0));
    table.Assign({}, options);
    CHECK(table.AwaitsInstrument(0));
    CHECK_FALSE(table.AwaitsInstrument(1));
    CHECK_FALSE(table.AwaitsInstrument(4));
    // a pad takes a free player, not the instrument's
    table.Assign({Pad(1)}, options);
    CHECK(table.AwaitsInstrument(0));
    // the players swapped: its seat is player 2's now
    table.Assign({}, options);
    CHECK(table.Remap({1, 0, 2, 3}));
    CHECK_FALSE(table.AwaitsInstrument(0));
    CHECK(table.AwaitsInstrument(1));
}

TEST_CASE("an SDL pad is a Stage Kit by Windows' subtype for its XInput slot, or its own") {
    // SDL reads an XInput Stage Kit as a plain gamepad (0x01); Windows says 9
    CHECK(ClassifySdlPad("Controller (XBOX 360 For Windows)", 0x045E, 0x028E, 0x01, 9).stage_kit);
    CHECK_FALSE(ClassifySdlPad("Controller (XBOX 360 For Windows)", 0x045E, 0x028E, 0x01, std::nullopt).stage_kit);
    CHECK(ClassifySdlPad("Stage Kit", 0, 0, 9, std::nullopt).stage_kit);
    CHECK_FALSE(ClassifySdlPad("Guitar", 0x1BAD, 0x0002, 0x01, 0x06).stage_kit);
}

TEST_CASE("an SDL pad's identity: its USB ids, and its serial where it has one") {
    CHECK(SdlPadGuid(0x045E, 0x028E, "") == "usb:045e:028e");
    CHECK(SdlPadGuid(0x045E, 0x028E, "A1B2") == "usb:045e:028e:A1B2");
    // two of one model with serials are two controllers to leave out
    CHECK(LeftOutKey("Xbox 360 Controller", SdlPadGuid(0x045E, 0x028E, "1")) !=
          LeftOutKey("Xbox 360 Controller", SdlPadGuid(0x045E, 0x028E, "2")));
}

TEST_CASE("a controller left out on v0.10 (name and SDL GUID) stays out") {
    // SDL's GUID for an Xbox 360 pad: bus 03, vendor 045e, product 028e
    const std::string list = "Xbox 360 Controller|030000005e0400008e02000000007200";
    SeatSource pad = Pad(1, "Xbox 360 Controller");
    pad.vendor = 0x045E;
    pad.product = 0x028E;
    pad.guid = SdlPadGuid(pad.vendor, pad.product, "");
    SeatSource other = Pad(2, "Xbox 360 Controller");
    other.vendor = 0x045E;
    other.product = 0x0719;
    other.guid = SdlPadGuid(other.vendor, other.product, "");
    SeatOptions options;
    options.left_out = list;
    SeatTable table;
    table.Assign({pad, other}, options);
    CHECK(PlayerOf(table, 1) == 0);
    CHECK(PlayerOf(table, 2) == 1);
}

TEST_CASE("Assign says whether any player's controllers changed") {
    SeatTable table;
    CHECK(table.Assign({Pad(1)}, {}));
    CHECK_FALSE(table.Assign({Pad(1)}, {}));
    CHECK(table.Assign({Pad(1), Pad(2)}, {}));
}
