#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Settings' Test connection for the GoCentral server (gocentral_address): asks
// its authentication port for a connection, as RB3 does first, and times the
// answer. Quazal's PRUDP v0 over UDP: a SYN, which GoCentral (nex-go) answers
// with an acknowledgement before anything else, whoever sends it. The SYN
// carries no name and nothing follows it, so nothing logs in and the server
// keeps no record. The answer's checksum is keyed with the game's access key,
// which says the server is set up for RB3 on the Xbox 360, as band3 needs.
// Plain sockets, no SDK, so the launcher can run it too.
namespace band3::gocentral {

// RB3's GoCentral ports on the Xbox 360: authentication, then the secure server
inline constexpr uint16_t kAuthPort = 7020;
// the Xbox 360's access key, which the checksums are keyed with
inline constexpr const char* kXbox360AccessKey = "d52d1e000328fbc724fde65006b88b56";

using Bytes = std::vector<uint8_t>;

// PRUDP v0's one-byte checksum of `data` under `access_key`
uint8_t Checksum(const uint8_t* data, size_t size, const std::string& access_key);

// A SYN from the game's port to the server's, asking to be acknowledged:
// `signature` is the connection signature it offers
Bytes SynPacket(uint32_t signature, const std::string& access_key = kXbox360AccessKey);

enum class Answer {
    // not PRUDP v0, or not an answer to a SYN
    kNone,
    // the SYN acknowledged, checksummed with `access_key`
    kAcknowledged,
    // the SYN acknowledged, but checksummed with another key: a GoCentral
    // set up for another console or game
    kOtherKey,
};
Answer ReadAnswer(const uint8_t* data, size_t size, const std::string& access_key = kXbox360AccessKey);

struct ServerCheck {
    enum class State { kIdle, kChecking, kReachable, kFailed };
    State state = State::kIdle;
    // gocentral_address as typed, and the address it was found at (a.b.c.d:port)
    std::string server;
    std::string address;
    // the round trips' median, in milliseconds, and how many answered
    double ping_ms = 0;
    int round_trips = 0;
    std::string error;
};

// Runs a check on this thread: a few seconds at most. `port` is the
// authentication port; `stopped` is asked every few milliseconds, and ends it
// early with the result so far.
ServerCheck RunServerCheck(const std::string& server, uint16_t port = kAuthPort,
                           const std::function<bool()>& stopped = [] { return false; });

// Starts a check of `server` on a thread of its own; one already going is left
// for this one, its result dropped.
void StartServerCheck(std::string server);
ServerCheck CurrentServerCheck();

// The check in a few words for a settings row: "Test", "Testing...", "34 ms",
// "No connection"
std::string ServerCheckValue(const ServerCheck& check);
// what it found, in a sentence or two, for the detail panel; empty while idle
std::string ServerCheckDetail(const ServerCheck& check);

}  // namespace band3::gocentral
