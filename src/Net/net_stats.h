#pragma once
#include <cstdint>
#include <vector>

// The game's own UDP traffic, counted: every datagram RB3's sockets send
// (WSASendTo) and receive (WSARecvFrom and its overlapped completion), in
// src/Hooks/net_calls.cpp, by this game's local port and the other end's
// address and port. Payload bytes only, as the guest sees them: no UDP or IP
// headers. For measuring what online play costs (the harness's net_stats);
// band3's own packets, Liveless Rooms' NAT punches among them, aren't counted.
namespace band3::net_stats {

struct Counts {
    uint64_t packets = 0;
    uint64_t bytes = 0;
};

struct Peer {
    uint16_t local_port = 0;  // host order; 0 if the socket's port couldn't be read
    uint32_t address = 0;     // IPv4, network order
    uint16_t port = 0;        // host order
    Counts sent;
    Counts received;
};

struct Snapshot {
    // since the first datagram counted (0 before any)
    uint64_t elapsed_ms = 0;
    Counts sent;
    Counts received;
    // in the order first seen
    std::vector<Peer> peers;
};

// Counts one datagram. Addresses in network order, ports in host order. Any
// thread; takes a lock.
void NoteSent(uint16_t local_port, uint32_t address, uint16_t port, uint32_t bytes);
void NoteReceived(uint16_t local_port, uint32_t address, uint16_t port, uint32_t bytes);

Snapshot Get();

}  // namespace band3::net_stats
