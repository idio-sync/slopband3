// Checks which player each device feeds (src/Input/player_slots.cpp).

#include <doctest/doctest.h>
#include <ostream>
#include <vector>
#include "src/Input/player_slots.h"

using namespace band3::input;

namespace {

// `seat`: the player (1-4) the pad had at the last assignment, 0 for a new pad
SlotDevice Pad(int seat = 0) { return {SlotDevice::Kind::kPad, 0, seat}; }
SlotDevice Synthetic() { return {SlotDevice::Kind::kSynthetic}; }
SlotDevice Virtual(int player) { return {SlotDevice::Kind::kVirtual, player}; }
SlotDevice SkippedCopy() { return {SlotDevice::Kind::kSkipped}; }

using Players = std::array<std::vector<size_t>, kPlayers>;
constexpr std::array<bool, kPlayers> kNoneReserved{};

}

TEST_CASE("pads feed players in the order they connected, synthetic devices player 1") {
    const Players players =
        AssignPlayers({Synthetic(), Pad(), Pad()}, kNoneReserved);
    // the pad first, which the game reads until one has been used
    CHECK(players[0] == std::vector<size_t>{1, 0});
    CHECK(players[1] == std::vector<size_t>{2});
    CHECK(players[2].empty());
}

TEST_CASE("a virtual instrument feeds its own player and pads go around it") {
    const Players players =
        AssignPlayers({Pad(), Virtual(2), Pad()}, {false, true, false, false});
    CHECK(players[0] == std::vector<size_t>{0});
    CHECK(players[1] == std::vector<size_t>{1});
    CHECK(players[2] == std::vector<size_t>{2});
}

TEST_CASE("several virtual instruments each keep their player") {
    const Players players = AssignPlayers(
        {Pad(), Virtual(1), Virtual(3), Pad()}, {true, false, true, false});
    CHECK(players[0] == std::vector<size_t>{1});
    CHECK(players[1] == std::vector<size_t>{0});
    CHECK(players[2] == std::vector<size_t>{2});
    CHECK(players[3] == std::vector<size_t>{3});
}

TEST_CASE("a reserved player stays free while its instrument replugs") {
    // player 2's instrument is between unplug and replug: no device, still reserved
    const Players players = AssignPlayers({Pad(), Pad()}, {false, true, false, false});
    CHECK(players[0] == std::vector<size_t>{0});
    CHECK(players[1].empty());
    CHECK(players[2] == std::vector<size_t>{1});
}

TEST_CASE("synthetic devices stay off player 1 while it has a virtual instrument") {
    const Players players =
        AssignPlayers({Synthetic(), Virtual(1)}, {true, false, false, false});
    CHECK(players[0] == std::vector<size_t>{1});
    for (int p = 1; p < kPlayers; p++) CHECK(players[p].empty());
}

TEST_CASE("pads past the last free player are left out") {
    const Players players = AssignPlayers(
        {Virtual(1), Virtual(2), Virtual(3), Pad(), Pad()}, {true, true, true, false});
    CHECK(players[3] == std::vector<size_t>{3});
    for (const auto& p : players) {
        for (size_t d : p) CHECK(d != 4);
    }
}

TEST_CASE("SDL's copy of a HID instrument is left out and later pads close up") {
    const Players players =
        AssignPlayers({Pad(), SkippedCopy(), Pad()}, kNoneReserved);
    CHECK(players[0] == std::vector<size_t>{0});
    CHECK(players[1] == std::vector<size_t>{2});
    CHECK(players[2].empty());
}

TEST_CASE("a pad keeps its player when a HID instrument before it unplugs") {
    // the guitar connected first: its SDL copy, then the guitar, then the pad
    Players players = AssignPlayers({SkippedCopy(), Pad(), Pad()}, kNoneReserved);
    CHECK(players[0] == std::vector<size_t>{1});
    CHECK(players[1] == std::vector<size_t>{2});
    // the guitar unplugs, and its copy with it
    players = AssignPlayers({Pad(2)}, kNoneReserved);
    CHECK(players[0].empty());
    CHECK(players[1] == std::vector<size_t>{0});
    // and plugs back in to the player it left
    players = AssignPlayers({SkippedCopy(), Pad(), Pad(2)}, kNoneReserved);
    CHECK(players[0] == std::vector<size_t>{1});
    CHECK(players[1] == std::vector<size_t>{2});
}

TEST_CASE("a new pad takes the lowest free player, around the pads that have one") {
    // listed first, as the SDK hands it the lowest free ordinal
    const Players players = AssignPlayers({Pad(), Pad(1), Pad(3)}, kNoneReserved);
    CHECK(players[0] == std::vector<size_t>{1});
    CHECK(players[1] == std::vector<size_t>{0});
    CHECK(players[2] == std::vector<size_t>{2});
}

TEST_CASE("a pad on a player a virtual instrument takes moves to a free one") {
    const Players players = AssignPlayers({Pad(1), Pad(2), Virtual(1)}, {true, false, false, false});
    CHECK(players[0] == std::vector<size_t>{2});
    CHECK(players[1] == std::vector<size_t>{1});
    CHECK(players[2] == std::vector<size_t>{0});
}

TEST_CASE("a pad left out takes a player that frees up") {
    Players players = AssignPlayers({Pad(), Pad(), Pad(), Pad(), Pad()}, kNoneReserved);
    for (const auto& p : players) {
        for (size_t d : p) CHECK(d != 4);
    }
    // player 2 unplugs
    players = AssignPlayers({Pad(1), Pad(3), Pad(4), Pad()}, kNoneReserved);
    CHECK(players[1] == std::vector<size_t>{3});
}

TEST_CASE("the launcher reads a device on the last player it doesn't feed") {
    CHECK(ProbePlayer({false, false, false, false}) == 3);
    // player 1's keyboard or second pad
    CHECK(ProbePlayer({true, false, false, false}) == 3);
    // player 4's pad
    CHECK(ProbePlayer({false, false, false, true}) == 2);
    CHECK(ProbePlayer({false, true, true, true}) == 0);
    // can't happen (a device feeds one player at most), but stays in range
    CHECK(ProbePlayer({true, true, true, true}) == 3);
}

TEST_CASE("a controller left out is found by its name and guid, letter case aside") {
    const std::string deck = LeftOutKey("Steam Deck", "03000000de2800000512000011010000");
    CHECK(deck == "Steam Deck|03000000de2800000512000011010000");
    const std::string list = "Xbox Series X Controller|abc; " + deck;
    CHECK(IsLeftOut(list, "steam deck|03000000DE2800000512000011010000"));
    CHECK_FALSE(IsLeftOut(list, LeftOutKey("Steam Deck", "ffff")));
    CHECK_FALSE(IsLeftOut("", deck));
}

TEST_CASE("toggling a controller adds it, then takes it out again") {
    const std::string deck = LeftOutKey("Steam Deck", "1234");
    std::string list = ToggleLeftOut("", deck);
    CHECK(list == deck);
    list = ToggleLeftOut(list, LeftOutKey("Guitar", "5678"));
    CHECK(list == "Steam Deck|1234;Guitar|5678");
    CHECK(ToggleLeftOut(list, deck) == "Guitar|5678");
    // stray separators and spaces from a hand-edited band3.toml go
    CHECK(ToggleLeftOut(" ;Guitar|5678 ;; ", deck) == "Guitar|5678;Steam Deck|1234");
}

TEST_CASE("a name can't break the list") {
    CHECK(LeftOutKey(" Pad; with|bars ", "1") == "Pad  with bars|1");
}

TEST_CASE("a left-out pad that connected first gives player 1 to the next pad") {
    // the Deck's own controls, then the singer's Xbox pad and a guitar
    const Players players = AssignPlayers({SkippedCopy(), Pad(), Pad()}, kNoneReserved);
    CHECK(players[0] == std::vector<size_t>{1});
    CHECK(players[1] == std::vector<size_t>{2});
    CHECK(players[2].empty());
}

TEST_CASE("the list's keys and their names") {
    const auto keys = LeftOutKeys(" Steam Deck|1234 ;;Guitar|5678");
    REQUIRE(keys.size() == 2);
    CHECK(keys[0] == "Steam Deck|1234");
    CHECK(LeftOutName(keys[0]) == "Steam Deck");
    CHECK(LeftOutName(keys[1]) == "Guitar");
}

TEST_CASE("a Steam Deck's own controls, by name or USB ids") {
    CHECK(IsSteamDeckControls("Steam Deck", 0, 0));
    CHECK(IsSteamDeckControls("Steam Deck Controller", 0, 0));
    CHECK(IsSteamDeckControls("Steam Virtual Gamepad", 0x28de, 0x1205));
    CHECK_FALSE(IsSteamDeckControls("Steam Virtual Gamepad", 0x28de, 0x11ff));
    CHECK_FALSE(IsSteamDeckControls("Xbox Series X Controller", 0x045e, 0x0b12));
}

TEST_CASE("player 1's pad comes before the keyboard, seated or new") {
    // a drum kit on player 1 is what the game reads, not the keyboard
    CHECK(AssignPlayers({Synthetic(), Pad()}, kNoneReserved)[0] == std::vector<size_t>{1, 0});
    CHECK(AssignPlayers({Synthetic(), Pad(1)}, kNoneReserved)[0] == std::vector<size_t>{1, 0});
    CHECK(AssignPlayers({Pad(1), Synthetic()}, kNoneReserved)[0] == std::vector<size_t>{0, 1});
    CHECK(AssignPlayers({Synthetic()}, kNoneReserved)[0] == std::vector<size_t>{0});
}

TEST_CASE("Swap to User moves two players' controllers, and a second swap builds on it") {
    // player 3's drums swap onto player 1's profile: player 1 reads the drums
    // (AssignPlayers' player 3) and player 3 the guitar
    const auto once = RemapRoute(kSameRoute, {2, 1, 0, 3});
    REQUIRE(once);
    CHECK(*once == PlayerRoute{2, 1, 0, 3});
    // then player 2 swaps with player 1: player 2 has the drums now
    const auto twice = RemapRoute(*once, {1, 0, 2, 3});
    REQUIRE(twice);
    CHECK(*twice == PlayerRoute{1, 2, 0, 3});
    // swapping back undoes it
    CHECK(RemapRoute(*once, {2, 1, 0, 3}) == kSameRoute);
}

TEST_CASE("a remap that doesn't name each player once is refused") {
    CHECK_FALSE(RemapRoute(kSameRoute, {0, 0, 2, 3}));
    CHECK_FALSE(RemapRoute(kSameRoute, {0, 1, 2, 4}));
    CHECK(RemapRoute(kSameRoute, kSameRoute) == kSameRoute);
}

TEST_CASE("after a swap the controllers move, and the keyboard stays on player 1") {
    // the keyboard, a guitar (player 1), a drum kit (player 2)
    const std::vector<SlotDevice> devices{Synthetic(), Pad(), Pad()};
    const Players players = AssignPlayers(devices, kNoneReserved);
    // as AssignPlayers has it until the game remaps
    for (uint32_t p = 0; p < kPlayers; p++) CHECK(RoutedDevices(players, devices, kSameRoute, p) == players[p]);
    const PlayerRoute swapped{1, 0, 2, 3};
    // player 1 plays the drums, the keyboard after them; player 2 the guitar alone
    CHECK(RoutedDevices(players, devices, swapped, 0) == std::vector<size_t>{2, 0});
    CHECK(RoutedDevices(players, devices, swapped, 1) == std::vector<size_t>{1});
    // the drum kit gone, player 1 still has the keyboard, so it stays connected
    const std::vector<SlotDevice> left{Synthetic(), Pad(1)};
    CHECK(RoutedDevices(AssignPlayers(left, kNoneReserved), left, swapped, 0) == std::vector<size_t>{0});
}

TEST_CASE("a virtual instrument swapped onto player 1 has the slot to itself") {
    // a pad on player 1, the virtual drums on player 3, swapped
    const std::vector<SlotDevice> devices{Synthetic(), Pad(), Virtual(3)};
    const Players players = AssignPlayers(devices, {false, false, true, false});
    const PlayerRoute swapped{2, 1, 0, 3};
    CHECK(RoutedDevices(players, devices, swapped, 0) == std::vector<size_t>{2});
    CHECK(RoutedDevices(players, devices, swapped, 2) == std::vector<size_t>{1});
}
