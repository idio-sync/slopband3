#pragma once
// Datagrams band3 sends from the game's own online socket (the Liveless Rooms
// NAT punch). On rexglue v0.11 the socket is the SDK's, reachable only through
// its NetDll exports from a game thread, so a send is queued here and goes out
// through the SDK's sendto at Quazal's next receive or poll (src/Hooks/net_calls.cpp),
// about a frame later while the game is online. Any thread.

#include <cstdint>
#include <vector>

namespace band3::net_calls {

// `address` and `port` in network order
void SendFromGameSocket(std::vector<uint8_t> datagram, uint32_t address, uint16_t port);

}  // namespace band3::net_calls
