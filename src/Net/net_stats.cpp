#include "src/Net/net_stats.h"
#include <chrono>
#include <mutex>

namespace band3::net_stats {

namespace {

std::mutex g_mutex;
Snapshot g_stats;
std::chrono::steady_clock::time_point g_start;

Peer& PeerFor(uint16_t local_port, uint32_t address, uint16_t port) {
    // the first datagram counted starts the clock
    if (g_stats.peers.empty()) g_start = std::chrono::steady_clock::now();
    // a handful of peers at most: a band of four and the sockets near the game's port
    for (Peer& peer : g_stats.peers) {
        if (peer.local_port == local_port && peer.address == address && peer.port == port) {
            return peer;
        }
    }
    Peer& peer = g_stats.peers.emplace_back();
    peer.local_port = local_port;
    peer.address = address;
    peer.port = port;
    return peer;
}

void Add(Counts& counts, uint32_t bytes) {
    counts.packets++;
    counts.bytes += bytes;
}

}  // namespace

void NoteSent(uint16_t local_port, uint32_t address, uint16_t port, uint32_t bytes) {
    std::lock_guard lock(g_mutex);
    Add(PeerFor(local_port, address, port).sent, bytes);
    Add(g_stats.sent, bytes);
}

void NoteReceived(uint16_t local_port, uint32_t address, uint16_t port, uint32_t bytes) {
    std::lock_guard lock(g_mutex);
    Add(PeerFor(local_port, address, port).received, bytes);
    Add(g_stats.received, bytes);
}

Snapshot Get() {
    std::lock_guard lock(g_mutex);
    Snapshot out = g_stats;
    if (!out.peers.empty()) {
        out.elapsed_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   std::chrono::steady_clock::now() - g_start)
                                                   .count());
    }
    return out;
}

}  // namespace band3::net_stats
