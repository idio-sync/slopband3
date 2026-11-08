// Checks how Steam Input's virtual pads are told apart from the controllers
// they copy (src/Input/steam_pads.cpp).

#include <doctest/doctest.h>
#include <map>
#include <vector>
#include "src/Input/steam_pads.h"

using namespace band3::input;

namespace {

constexpr uint16_t kHarmonix = 0x1bad, kDrums = 0x0003;
constexpr uint16_t kMicrosoft = 0x045e, kWireless360 = 0x02a1;
constexpr uint16_t kValve = 0x28de, kDeck = 0x1205, kSteamPad = 0x11ff;
constexpr uint32_t kA = 1u << 0, kB = 1u << 1, kX = 1u << 2, kY = 1u << 3;

// the controllers SDL has, polled every 5 ms as the test moves time on
struct Rig {
    SteamPadMatcher matcher;
    std::map<uint32_t, PadSample> pads;
    uint64_t now = 1000;
    bool changed = false;

    void Add(uint32_t id, bool steam, uint16_t vendor, uint16_t product, uint32_t held = 0) {
        pads[id] = {id, steam, vendor, product, held};
    }
    void Remove(uint32_t id) { pads.erase(id); }
    void Hold(uint32_t id, uint32_t buttons) { pads[id].buttons = buttons; }
    void Poll() {
        std::vector<PadSample> samples;
        for (const auto& [id, pad] : pads) samples.push_back(pad);
        changed = matcher.Update(samples, now) || changed;
    }
    // moves time on by `ms`, polling as it goes
    void Wait(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 5) {
            now += 5;
            Poll();
        }
    }
    // `ids` press `buttons` (the first at once, each next `lag` ms later), and
    // let go a while after
    void Press(std::vector<uint32_t> ids, uint32_t buttons, uint64_t lag = 5) {
        for (uint32_t id : ids) {
            Hold(id, buttons);
            Wait(lag);
        }
        Wait(60);
        for (uint32_t id : ids) Hold(id, 0);
        Wait(200);
    }
};

}

TEST_CASE("Steam's ignore list keeps only Valve's own devices") {
    CHECK(SteamHiddenDevices("0x2808/0x1015,0x28de/0x1205, 0x1bad/0x0003,0x28DE/0x1002,0x045e/0x0719") ==
          "0x28de/0x1205,0x28DE/0x1002");
    CHECK(SteamHiddenDevices("") == "");
    CHECK(SteamHiddenDevices("0x1bad/0x0003") == "");
    CHECK(IgnoreListSize("0x2808/0x1015,,0x28de/0x1205, ") == 2);
    CHECK(IgnoreListSize("") == 0);
}

TEST_CASE("a Steam pad naming a controller SDL reads is its copy before anything is pressed") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kHarmonix, kDrums);
    rig.Poll();
    CHECK(rig.matcher.IsCopy(2));
    CHECK(rig.matcher.MatchedTo(2) == 0);
    CHECK(rig.changed);
}

TEST_CASE("the Deck's own controls, which SDL can't read past Steam, play") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kDeck);
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));
    // and with nothing else connected
    rig.Remove(1);
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));
}

TEST_CASE("a pad Steam hasn't named yet is left out while a controller plays, and matched by input") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kSteamPad);  // "Steam Virtual Gamepad"
    rig.Poll();
    CHECK(rig.matcher.IsCopy(2));
    CHECK(rig.matcher.MatchedTo(2) == 0);
    rig.changed = false;
    rig.Press({1, 2}, kA);
    CHECK(rig.matcher.MatchedTo(2) == 0);  // one could be chance
    rig.Press({1, 2}, kX | kY);
    CHECK(rig.matcher.IsCopy(2));
    CHECK(rig.matcher.MatchedTo(2) == 1);
    CHECK(rig.changed);
}

TEST_CASE("a pad Steam hasn't named yet plays alone, and once it presses what no controller does") {
    Rig rig;
    rig.Add(2, true, kValve, kSteamPad);
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));  // nothing else to copy
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Poll();
    CHECK(rig.matcher.IsCopy(2));
    rig.Press({2}, kA);
    rig.Press({2}, kB);
    CHECK_FALSE(rig.matcher.IsCopy(2));
}

TEST_CASE("a pad is guessed again once Steam names it") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kSteamPad);
    rig.Poll();
    REQUIRE(rig.matcher.IsCopy(2));
    rig.Add(2, true, kValve, kDeck);  // Steam's file says: the Deck's controls
    rig.changed = false;
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));
    CHECK(rig.changed);
}

TEST_CASE("a copy whose press shows up before its controller's still matches") {
    Rig rig;
    rig.Add(1, false, kMicrosoft, kWireless360);
    rig.Add(2, true, kValve, kSteamPad);
    rig.Poll();
    for (uint32_t button : {kA, kB, kX}) rig.Press({2, 1}, button, 20);
    CHECK(rig.matcher.IsCopy(2));
}

TEST_CASE("Steam's stale name is overturned when the pad presses what no controller does") {
    // Steam's file still names the drums for the pad the Deck's controls now have
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kHarmonix, kDrums);
    rig.Poll();
    REQUIRE(rig.matcher.IsCopy(2));
    rig.changed = false;
    rig.Press({2}, kA);
    CHECK(rig.matcher.IsCopy(2));
    rig.Press({2}, kB);
    CHECK_FALSE(rig.matcher.IsCopy(2));
    CHECK(rig.changed);
}

TEST_CASE("the controller pressing alone tells it apart from a pad that isn't its copy") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kHarmonix, kDrums);
    rig.Poll();
    rig.Press({1}, kA);
    rig.Press({1}, kB);
    CHECK_FALSE(rig.matcher.IsCopy(2));
}

TEST_CASE("a copy plays again once its controller is unplugged and Steam keeps the pad") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kSteamPad);
    rig.Poll();
    for (uint32_t button : {kA, kB, kX}) rig.Press({1, 2}, button);
    REQUIRE(rig.matcher.IsCopy(2));
    rig.changed = false;
    rig.Remove(1);
    rig.Poll();
    // not at once: Steam takes its pad away a moment after
    CHECK(rig.matcher.IsCopy(2));
    rig.Wait(SteamPadMatcher::kGoneGraceMs - 100);
    CHECK(rig.matcher.IsCopy(2));
    CHECK_FALSE(rig.changed);
    rig.Wait(200);
    CHECK_FALSE(rig.matcher.IsCopy(2));
    CHECK(rig.changed);
}

TEST_CASE("a copy guessed from Steam's ids stays left out while Steam takes its pad away") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kHarmonix, kDrums);
    rig.Poll();
    REQUIRE(rig.matcher.IsCopy(2));
    rig.Remove(1);
    rig.Wait(30);
    CHECK(rig.matcher.IsCopy(2));
    rig.Remove(2);
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));
}

TEST_CASE("a controller back within the grace is the same as before") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kSteamPad);
    rig.Poll();
    for (uint32_t button : {kA, kB}) rig.Press({1, 2}, button);
    REQUIRE(rig.matcher.IsCopy(2));
    rig.Remove(1);
    rig.Wait(100);
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Wait(SteamPadMatcher::kGoneGraceMs);
    CHECK(rig.matcher.IsCopy(2));
}

TEST_CASE("two players pressing the same button at once now and then don't make a copy") {
    // the Deck's controls (Steam's) and the drums (SDL's) are two players
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kValve, kDeck);
    rig.Poll();
    rig.Press({1, 2}, kA);  // by chance, together
    rig.Press({1}, kB);
    rig.Press({2}, kX);
    rig.Press({1, 2}, kA);  // and again
    rig.Press({1}, kY);
    CHECK_FALSE(rig.matcher.IsCopy(2));
}

TEST_CASE("with two of the same controller, each copy matches its own") {
    Rig rig;
    rig.Add(1, false, kMicrosoft, kWireless360);
    rig.Add(2, false, kMicrosoft, kWireless360);
    rig.Add(3, true, kMicrosoft, kWireless360);
    rig.Add(4, true, kMicrosoft, kWireless360);
    rig.Poll();
    for (uint32_t button : {kA, kB, kX}) {
        rig.Press({1, 3}, button);
        rig.Press({2, 4}, button);
    }
    CHECK(rig.matcher.IsCopy(3));
    CHECK(rig.matcher.IsCopy(4));
    CHECK(rig.matcher.MatchedTo(3) == 1);
    CHECK(rig.matcher.MatchedTo(4) == 2);
}

TEST_CASE("buttons held as a controller connects aren't presses") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Poll();
    rig.Add(2, true, kValve, kDeck, kA | kB);
    rig.Poll();
    rig.Wait(300);
    CHECK_FALSE(rig.matcher.IsCopy(2));
    rig.Hold(1, kA);
    rig.Wait(300);  // a press of the drums' alone
    rig.changed = false;
    rig.Wait(300);
    CHECK_FALSE(rig.changed);  // nothing new: steady
}

TEST_CASE("a Steam pad's verdict is gone once it is") {
    Rig rig;
    rig.Add(1, false, kHarmonix, kDrums);
    rig.Add(2, true, kHarmonix, kDrums);
    rig.Poll();
    REQUIRE(rig.matcher.IsCopy(2));
    rig.changed = false;
    rig.Remove(2);
    rig.Poll();
    CHECK_FALSE(rig.matcher.IsCopy(2));
    CHECK(rig.changed);
}
