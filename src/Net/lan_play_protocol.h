#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// LAN Play's discovery protocol: a band3 that is hosting broadcasts one small UDP
// announcement a second, and the others on the LAN list who they hear. Encoding,
// decoding and the list of hosts only; the sockets are the caller's.
//
// The packet, integers big-endian, strings as a length byte then that many bytes
// (no NUL):
//   u32 magic "B3LN" | u8 version | u64 session | u16 liveless_port | u16 clock_port
//   | u8 players | u8 max_players | name | build
// Bytes after build are ignored, so a later version can append fields without
// breaking this one; a version above ours is refused instead, since a change to the
// fields above would make them mean something else.
//
// Addresses are uint32_t in network byte order, as band3::net has them.
namespace band3::lan {

inline constexpr uint16_t kDiscoveryPort = 9110;
inline constexpr uint32_t kMagic = 0x42334C4E;  // "B3LN"
inline constexpr uint8_t kVersion = 1;
// Longest name and build the packet carries; Encode cuts, Decode refuses a longer one
inline constexpr size_t kMaxName = 15, kMaxBuild = 47;

struct Announcement {
    uint64_t session = 0;        // random per band3 run
    std::string name;            // player 1's profile name, up to 15 chars
    uint16_t liveless_port = 9103;
    uint16_t clock_port = 0;     // the host's clock socket
    std::string build;           // band3 build tag, up to 47 chars
    uint8_t players = 0, max_players = 4;
};

std::vector<uint8_t> Encode(const Announcement&);
// nullopt: not ours, or malformed
std::optional<Announcement> Decode(std::span<const uint8_t>);

// 10/8, 172.16/12, 192.168/16, 100.64/10 (carrier-grade NAT, which Tailscale and
// the like also use), and 127/8 for a game on the same machine. Announcements only
// leave by interfaces with one of these, so a name isn't broadcast on a public one.
bool PrivateAddress(uint32_t address_network_order);

struct HostEntry {
    Announcement announcement;
    uint32_t address = 0;
    std::chrono::steady_clock::time_point heard;
};

// The hosts heard lately. A host that stops announcing is gone 3 s after its last one.
class HostList {
public:
    // Announcements carrying own_session are this run's own, heard back off the broadcast.
    explicit HostList(uint64_t own_session);

    // One entry per session: a later announcement replaces the earlier, address included.
    void Heard(const Announcement&, uint32_t address, std::chrono::steady_clock::time_point now);
    // Drops the expired; sorted by name (then session, so equal names keep their order)
    std::vector<HostEntry> Current(std::chrono::steady_clock::time_point now);

private:
    uint64_t own_session_;
    std::vector<HostEntry> hosts_;
};

}  // namespace band3::lan
