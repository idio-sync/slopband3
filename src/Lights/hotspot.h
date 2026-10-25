#pragma once
#include <cstdint>
#include <string>

// A Wi-Fi network of this machine's own (wifi_hotspot), for the wireless Stage
// Kits (Pico W) to join where there's no other Wi-Fi, and phones too, for the
// web page (the Music Library's QR code shows how to join it).
// - On a Steam Deck running Linux, NetworkManager runs it, through nmcli. It
//   takes the Deck's Wi-Fi off the network it was on, which NetworkManager
//   joins again once the hotspot stops.
// - On Windows (not through Proton, which has no Wi-Fi Direct), Wi-Fi Direct's
//   legacy mode does (wifi_direct_network.h), which needs no internet
//   connection and leaves the network the PC is on alone where the card can
//   do both. It goes down with band3; band3 starts it again if Windows stops it.
// Not under the test harness; elsewhere nothing starts. nmcli and Wi-Fi Direct
// run on a thread of their own.
namespace band3::lights::hotspot {

// with lights::Start and Stop
void Start();
// takes the hotspot down if band3 started it; at exit
void Stop();

// takes wifi_hotspot, its name and its password as they are now, from the UI
// thread (the cvars' text isn't safe to read from another): at Start, and as
// the Settings screen changes them
void Follow();

struct Status {
    enum class State { kOff, kStarting, kOn, kProblem };
    State state = State::kOff;
    // kOn: the network's name and password, and this machine's address on it
    // ("10.42.0.1" on a Deck, "192.168.137.1" on Windows, empty until Windows
    // gives it one); kProblem: what's wrong, in words
    std::string name;
    std::string password;
    std::string address;
    // kOn: nothing hands out addresses (hotspot_plan.h's kLinkLocal on a Deck,
    // a 169.254.x.x address on Windows), so a device that joins picks its own
    bool link_local = false;
    // kOn on Windows: the network's broadcast address, in network order, for
    // the lights (lights.cpp's BroadcastsNow); 0 elsewhere, where
    // net::OtherNetworkBroadcasts finds it
    uint32_t broadcast = 0;
    std::string problem;
};
Status Current();

// kOn and the devices that join get addresses: phones can reach the web page
// on it, so the Music Library shows how to join (song_pick_qr.h)
inline bool PhonesCanJoin(const Status& status) {
    return status.state == Status::State::kOn && !status.link_local && !status.address.empty();
}

}
