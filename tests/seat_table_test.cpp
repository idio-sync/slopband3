// Checks band3's player rules on rexglue 0.11 (src/Input/v011/seat_table.h):
// which controllers each of the game's players reads, as v0.10's player
// assignment had them (player_slots.h's rules over the seat driver's sources).

#include <doctest/doctest.h>

#include <cstdint>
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

TEST_CASE("Assign says whether any player's controllers changed") {
    SeatTable table;
    CHECK(table.Assign({Pad(1)}, {}));
    CHECK_FALSE(table.Assign({Pad(1)}, {}));
    CHECK(table.Assign({Pad(1), Pad(2)}, {}));
}
