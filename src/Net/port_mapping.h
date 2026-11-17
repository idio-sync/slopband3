#pragma once
#include <cstdint>
#include <string>
#include <string_view>

// Opening liveless_port on the router, as RB3Enhanced does, so players over
// the internet reach this game without a hand-made port forward: PCP first,
// then NAT-PMP, then UPnP (miniupnpc). The port is open only while the game
// is online: anyone on the internet can send the game's 2010 network code
// packets through it, so it isn't left open while nothing listens. At start
// band3 only asks the router its public address (NAT-PMP's or UPnP's
// question, which maps nothing), which XNetGetTitleXnAddr and Discord's Ask to
// Join tell joining players when nothing better knows it; the game's online
// socket opening maps the port, and its closing deletes the mapping again.
// Runs on a thread of its own from online::Start (port_mapping_lifecycle.h);
// Stop deletes any mapping. The bytes are port_mapping_protocol.h's.
namespace band3::port_mapping {

enum class State {
    kOff,        // not started: liveless or liveless_port_mapping off, or the harness guard
    kLooking,    // asking the router its public address, at start; nothing mapped
    kWaiting,    // the port stays closed until the game goes online
    kSearching,  // the game is online: asking the router to forward the port
    kMapped,     // the router forwards the port to this PC
    kFailed,     // the game is online, and no way the router offers mapped the port
    kRemoved,    // the game left online, and the mapping was deleted; maps again online
};

enum class Method { kNone, kPcp, kNatPmp, kUpnp };

// As the test server's port_mapping_status and port_mapping= wait say it.
inline std::string_view StateName(State state) {
    switch (state) {
        case State::kOff: return "off";
        case State::kLooking: return "looking";
        case State::kWaiting: return "waiting";
        case State::kSearching: return "searching";
        case State::kMapped: return "mapped";
        case State::kFailed: return "failed";
        case State::kRemoved: return "removed";
    }
    return "off";
}

inline constexpr State kStates[] = {State::kOff,    State::kLooking, State::kWaiting, State::kSearching,
                                    State::kMapped, State::kFailed,  State::kRemoved};

inline std::string_view MethodName(Method method) {
    switch (method) {
        case Method::kPcp: return "pcp";
        case Method::kNatPmp: return "natpmp";
        case Method::kUpnp: return "upnp";
        case Method::kNone: break;
    }
    return "";
}

// As players know them, for the log.
inline std::string_view MethodLabel(Method method) {
    switch (method) {
        case Method::kPcp: return "PCP";
        case Method::kNatPmp: return "NAT-PMP";
        case Method::kUpnp: return "UPnP";
        case Method::kNone: break;
    }
    return "";
}

struct Status {
    State state = State::kOff;
    Method method = Method::kNone;  // what mapped it or told the address, or was last tried
    // the router's public address, network order, 0 until it says (asked at
    // start, or with a mapping), kept once known; a private one (a router
    // behind another) shows here but isn't advertised
    uint32_t external_ipv4 = 0;
    uint16_t port = 0;     // liveless_port, mapped the same inside and out
    uint32_t lease_s = 0;  // what the router granted while mapped; 0 for UPnP's permanent ones
    std::string error;     // why it isn't mapped, or why the address isn't known; or empty
};

struct Config {
    uint16_t port = 0;
    // the overrides: liveless_gateway (host[:port], instead of the default
    // route's gateway on 5351) and liveless_upnp_url (a root description URL,
    // instead of SSDP discovery)
    std::string gateway;
    std::string upnp_url;
    // under the test harness (test_port set), each way runs only with its
    // override, so no test reaches the real router
    bool harness = false;
};

// From online::Start, before the game runs: asks the router its public
// address. Any thread may call the others.
void Start(const Config& config);
// Deletes the mapping (waiting about a second for the router), then ends the
// thread; a router that hasn't answered by then is left to let it lapse.
void Stop();
// The game's online socket opened (true) or closed (false), from
// liveless_join's NoteGameSocket and NoteSocketClosed: the port is mapped
// while it's open, and the mapping deleted once it has been closed for a few
// seconds (joining a game closes it and opens it again within a second).
void SetGameOnline(bool online);
Status GetStatus();
// The router's public address once it's said one (at start, or mapping),
// while that's a public address, else 0; network order. Never locks: the game
// thread's XNetGetTitleXnAddr asks it.
uint32_t ExternalAddress();
// Whether the mapping asked for as the game went online is done with: mapped,
// failed, or not asked for at all (off), or 10 s have passed since the game
// went online. The Rooms port check waits for it, so it doesn't read a port
// the router hasn't opened yet as closed.
bool Settled();

}  // namespace band3::port_mapping
