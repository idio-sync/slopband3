#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// band3's Liveless Rooms client, as the rest of band3 sees it: the game's
// hooks, the Rooms menu, the test server and online::Start. With
// liveless_rooms on, band3 logs in to RB3Enhanced's Rooms server for a code,
// and a player joins another by theirs instead of typing an address. The
// connection runs on a thread of its own; these are safe from any thread, and
// the ones the game thread calls never wait on it. Implemented in
// src/Hooks/liveless_rooms.cpp; the packets are liveless_rooms_protocol.h's.
namespace band3::rooms {

// Shared by the client, harness and Rooms menu: one to eight ASCII letters or digits.
bool IsValidCode(std::string_view code);

enum class State {
    kOff,           // liveless_rooms off, or not started
    kConnecting,    // looking up and connecting to the server
    kConnected,     // connected, logging in
    kLoggedIn,      // has a code; joins can go
    kDisconnected,  // was logged in, and the connection went
    kFailed,        // never got as far as logging in
};

// As the test server's rooms_status and rooms= wait say it.
inline std::string_view StateName(State state) {
    switch (state) {
        case State::kOff: return "off";
        case State::kConnecting: return "connecting";
        case State::kConnected: return "connected";
        case State::kLoggedIn: return "logged_in";
        case State::kDisconnected: return "disconnected";
        case State::kFailed: return "failed";
    }
    return "off";
}

// Whether players elsewhere reach this game: band3-rooms sends a datagram to
// the game's port at the address the connection comes from, and the port is
// open if it arrives within Session::kProbeWait. Checked each time the game
// goes online, once the router's port mapping is done with (port_mapping.h's
// Settled: mapped, failed, or 10 s on), and when asked (CheckPort). A server without the check
// (RBEnhanced's, the mock) never gets asked.
enum class PortCheck {
    kNotChecked,   // not yet: the game isn't online, or the server hasn't said it checks
    kChecking,     // asked; waiting for the datagram
    kOpen,         // it arrived
    kClosed,       // it didn't
    kUnsupported,  // logged in, and the server doesn't check ports
};

// As the test server's rooms_status says it.
inline std::string_view PortCheckName(PortCheck check) {
    switch (check) {
        case PortCheck::kNotChecked: return "not_checked";
        case PortCheck::kChecking: return "checking";
        case PortCheck::kOpen: return "open";
        case PortCheck::kClosed: return "closed";
        case PortCheck::kUnsupported: return "unsupported";
    }
    return "not_checked";
}

// IPv4 addresses in network order, 0 for none.
struct Status {
    State state = State::kOff;
    std::string server;        // liveless_rooms_server, as typed
    std::string code;          // this player's, once logged in
    uint32_t public_ipv4 = 0;  // this PC's address as the server saw it
    // the address XNetGetTitleXnAddr last told the game is this PC's, which
    // players joining it dial
    uint32_t advertised_ipv4 = 0;
    std::string error;         // the last thing that went wrong, or empty
    // seconds until it connects again by itself, after the connection went
    // (state disconnected or failed); 0 when it won't
    int retry_in_s = 0;
    int attempt = 0;  // which connection this is since Start or Connect, from 1
    // the last game a join went to
    std::string last_join_user;
    uint32_t last_join_ipv4 = 0;
    // whether the game's online socket (NetDll_bind's) is open: it's gone
    // online, and not left Play on Xbox Live since. A join and a NAT punch
    // both need it.
    bool game_socket_seen = false;
    // a join found while the game wasn't online yet, waiting for it to go
    // online (Join takes it there); and why the last such join didn't happen
    bool join_waiting_online = false;
    std::string join_error;
    // the port check: where it got, the port it was of (0 before the first),
    // and whether this connection's server does them
    PortCheck port_check = PortCheck::kNotChecked;
    uint16_t port_check_port = 0;
    bool port_check_supported = false;
    // the game is online and the router is still being asked to open the
    // port: the check waits for it
    bool port_opening = false;
};

// Whether liveless_rooms is on and Start ran. Any thread; the game thread's
// Friends-button hook asks it.
bool Enabled();

// A copy of the client's status. Any thread (the Rooms menu's, the test server's).
Status GetStatus();

// Joins the game with `code` (any case; 1-8 letters and digits) once the server
// answers, first taking the game online if it isn't (online::GoOnline: the
// join then waits for it, join_waiting_online). Returns an error (one is a
// song playing), or empty when the request went. Any thread (the Rooms menu's, the test server's); doesn't wait
// for the server.
std::string Join(std::string code);

// Connects again after a disconnect or a failure, now rather than when the
// client would by itself. Returns an error, or empty. The Rooms menu's or the test
// server's thread; waits for the old connection's thread to end.
std::string Connect();

// Checks the game's port again now (the Rooms menu's CHECK PORT): an error
// (not online, a server without the check, one asked for in the last
// half-minute), or empty once it's on its way; the result comes in GetStatus.
// `drop_probe` is the test harness's: the datagram is thrown away as it
// arrives, so the check finds the port closed. Any thread; doesn't wait.
std::string CheckPort(bool drop_probe = false);

// The game's socket hooks (net_calls.cpp), for each datagram the game would
// receive: whether it's the port check's (kProbeMagic and the token of the
// check waiting for it), which is taken and noted, and goes no further. Any
// other datagram, a wrong token's included, is the game's. Any thread; a
// datagram that doesn't start "B3PC" costs a compare.
bool TakeProbe(const uint8_t* data, size_t size);

// This PC's public address as the server last saw it: 0 until logged in, kept
// while the client reconnects by itself (so the game goes on telling players
// it through a dropped connection), and 0 again after Connect until it logs
// in. The game thread's XNetGetTitleXnAddr hook calls it, so it never locks.
uint32_t PublicAddress();

// The game thread's XNetGetTitleXnAddr hook: the address it gave the game, for
// GetStatus. (A NAT punch sends from the game's online socket, which
// liveless_join.h keeps.)
void NoteAdvertised(uint32_t ipv4);

// Start: from online::Start, before the game runs, when liveless_rooms is on
// and allowed. Stop: from the app's shutdown, before the test server stops
// and the kernel goes; waits for the connection's thread to end.
void Start();
void Stop();

// The overshell's Friends button opens the Rooms menu: its hook (the game
// thread) calls RequestPanel, and the in-game dialog (the UI thread) takes the request
// with PanelRequested, which clears it.
bool PanelRequested();
void RequestPanel();

}  // namespace band3::rooms
