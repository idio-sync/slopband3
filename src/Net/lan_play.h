#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "src/Net/lan_play_protocol.h"

// LAN Play: band3s on one network find each other without a code or a server.
// While Liveless is on, one thread here holds the discovery socket (UDP
// kDiscoveryPort, shared by every band3 on the PC) and this game's clock socket
// (its own port, carried in the announcement for the clock channel). Once a
// second it announces this game, if it's online with room in its band, no song
// playing and not in another game's band (lan_play_protocol.h's
// WhyNotAnnouncing), to the broadcasts of the networks with a private address
// only (AnnounceTargets); it keeps the hosts it hears in a HostList. Joining one is Liveless's own join
// (liveless_join.h), so the host needs nothing but to be online.
//
// The sockets and the thread are src/Net/lan_play.cpp's; the game's side (what
// GameInfo says, the join) is src/Hooks/lan_play.cpp's.
namespace band3::lan {

struct Status {
    bool running = false;      // Start ran and the discovery socket is open
    bool announcing = false;   // the last second's announcement went out
    std::vector<HostEntry> hosts;
    // in another game's band (JoinState), and that game's address, network order
    bool joined_other = false;
    uint32_t joined_address = 0;
    // why it isn't running (the discovery port taken), or empty
    std::string error;
};

// From online::Start, when liveless is on: opens the sockets and starts the
// thread, which asks `game_info` once a second (any thread may answer it).
void Start(std::function<GameInfo()> game_info);
// From online::Stop, before the kernel goes: game_info's answers need it.
void Stop();
bool Running();
Status GetStatus();

// Joins the host heard with `session` as Liveless's join does (taking the game
// online first if it isn't), and marks this game a LAN guest. An error, or
// empty. Any thread but the game's. Implemented in src/Hooks/lan_play.cpp.
std::string Join(uint64_t session);
// Joined from the LAN list, and still in that band
bool IsLanGuest();
// This game's clock socket's port, host order; 0 while LAN Play isn't running
uint16_t ClockPort();
// A join this game made by another way (a Rooms code, Discord, the search's
// liveless_connect), to `address` (network order): it stops announcing until it
// leaves online. Any thread.
void NoteJoinedOther(uint32_t address);
// The game heard its join was turned away (JoinResultMsg, liveless.cpp): it's
// in no other band, so it's announced again. Any thread.
void NoteJoinFailed();

// For Join: the host heard with `session`, if it's still listed
std::optional<HostEntry> FindHost(uint64_t session);
// For Join: a join from the LAN list to `address` went ahead
void NoteLanJoin(uint32_t address);

// What the game says of itself (src/Hooks/lan_play.cpp), for Start
GameInfo CurrentGameInfo();

}  // namespace band3::lan
