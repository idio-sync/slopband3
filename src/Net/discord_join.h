#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Discord's Ask to Join for band3 (discord_join): a host's activity carries a
// join secret with its game's address, a friend asks to join, the host says yes
// in band3's overlay, and the friend's band3 is handed the secret and joins.
// This is the part with no I/O: the secret, when a host can be joined, the
// requests waiting for an answer and reading what Discord sends. The Discord
// worker (discord.cpp) feeds it and sends what it says.
namespace band3::discord_join {

using Clock = std::chrono::steady_clock;

// IPv4 in network order, dotted
std::string Ipv4Text(uint32_t address);

// What a join secret carries, IPv4 addresses in network order: the host's
// public address and liveless_port, and its address on its own network, for a
// joiner behind the same router. As text, b3j1:<public>:<port>:<local>; a
// later version could carry a room code.
struct Secret {
    uint32_t public_ipv4 = 0;
    uint16_t port = 0;
    uint32_t local_ipv4 = 0;
};

// Discord's limit on a secret's length
inline constexpr size_t kMaxSecretLength = 128;

std::string EncodeSecret(const Secret& secret);
// nullopt for anything EncodeSecret doesn't make: another version, an address
// of 0, a port outside 1-65535, extra text
std::optional<Secret> DecodeSecret(std::string_view text);

// Where a joiner goes: the host's local address when the joiner's own public
// address (`own_public_ipv4`, 0 when unknown) is the host's, as two games
// behind one router can't reach each other through it; else the public one.
uint32_t JoinAddress(const Secret& host, uint32_t own_public_ipv4);

inline constexpr int kMaxPlayers = 4;

// What decides whether friends can ask to join this game.
struct HostState {
    bool join_setting = false;  // discord_join
    bool liveless = false;
    bool refused = false;       // Discord refused the join events' subscription
    bool in_song = false;
    int players = 0;            // in the band, this PC's and other games'
    uint32_t public_ipv4 = 0;   // band3's public address (online::KnownPublicAddress), 0 for none
};

// Empty when friends can ask to join, else why not, for the log and the harness.
std::string WhyNotJoinable(const HostState& state);

// A friend asking to join, and when the request arrived.
struct Request {
    std::string user_id;
    std::string name;
    Clock::time_point received;
};

// Discord's own requests lapse after 30 s, and so do band3's.
inline constexpr auto kRequestLifetime = std::chrono::seconds(30);

// The requests waiting for the host's answer, oldest first; the overlay shows
// the first.
class Requests {
public:
    // A newer request from someone already asking takes the older one's place
    // (and its age), so the friend asking again doesn't queue twice.
    void Add(Request request);
    // Drops the requests kRequestLifetime old at `now`, returning them.
    std::vector<Request> Expire(Clock::time_point now);
    // The one to answer next, or null.
    const Request* Front() const;
    // Takes the request from `user_id` out of the queue.
    std::optional<Request> Take(std::string_view user_id);
    std::vector<Request> TakeAll();
    const std::deque<Request>& All() const { return requests_; }
    size_t Size() const { return requests_.size(); }
    bool Empty() const { return requests_.empty(); }

private:
    std::deque<Request> requests_;
};

// The activity's party ID, which stays the same through a band3 session.
std::string PartyId(uint64_t random);

// What an activity offers friends while the host can be joined.
struct Party {
    std::string id;
    int players = 1;
    std::string secret;
};

// A frame Discord sent (opcode 1), as far as band3 reads it.
struct Event {
    enum class Kind {
        kOther,        // a reply to a command, or an event band3 doesn't take
        kReady,        // the handshake's answer
        kJoin,         // ACTIVITY_JOIN: a host let this player in
        kJoinRequest,  // ACTIVITY_JOIN_REQUEST: a friend asks to join this game
        kError,        // evt ERROR: a command failed
    };
    Kind kind = Kind::kOther;
    std::string cmd;    // the command a reply answers; DISPATCH for events
    std::string evt;
    std::string nonce;  // the command's, for replies
    std::string secret;     // kJoin
    std::string user_id;    // kJoinRequest; kReady's is the signed-in account's
    std::string user_name;  // a display name: global_name, else username
    int error_code = 0;     // kError
    std::string error_message;
};

// nullopt when it isn't a JSON object. A kJoinRequest whose user ID isn't a
// Discord ID (1-20 digits) comes back as kOther, ignored.
std::optional<Event> ParseEvent(std::string_view json);

// What the harness's discord_status and the overlay show. IPv4 in network order.
struct Status {
    bool running = false;    // discord_enabled at startup
    bool connected = false;  // to the Discord client
    std::string user;        // the signed-in account's name
    bool join_setting = false;
    bool subscribed = false;  // Discord took the join events' subscription
    bool refused = false;     // and didn't: joining is off for this session
    bool joinable = false;
    std::string not_joinable;  // why not, when it isn't
    std::string secret;        // offered while joinable
    std::string party;
    int players = 0;
    uint32_t public_ipv4 = 0;
    std::vector<Request> requests;  // waiting, oldest (the one showing) first
    // a request accepted, waiting for the game to go online before the invite
    std::string accepting_user;
    std::string accepting_name;
    // the last friend invited (accepted) and turned down, by user ID
    std::string last_invited;
    std::string last_declined;
    // the joiner's side: where the last join from Discord went (ip:port)
    std::string last_join;
    // what the overlay says for a moment (going online, a join, an error), and
    // when it was said; a new one bumps notice_id
    std::string notice;
    bool notice_error = false;
    uint64_t notice_id = 0;
    Clock::time_point notice_at{};
    // the last error Discord sent, or a join that couldn't go
    std::string error;
};

}  // namespace band3::discord_join
