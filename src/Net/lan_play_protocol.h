#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "src/Net/broadcast_addresses.h"
#include "src/Net/lan_clock.h"

// LAN Play's discovery protocol: a band3 that is hosting broadcasts one small UDP
// announcement a second, and the others on the LAN list who they hear. Encoding,
// decoding, the list of hosts and the service's decisions (whether to announce,
// whether this game is in another's band); the sockets are lan_play.h's.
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
//
// The clock channel (stage 2) goes between a LAN guest and its host's clock port,
// integers big-endian, doubles as their IEEE bits big-endian:
//   request: u32 magic "B3LC" | u8 version | u8 kind 1 | i64 t0
//   reply:   u32 magic "B3LC" | u8 version | u8 kind 2 | i64 t0 | i64 t1 | i64 t2
//            | i64 host_us | f64 song_ms | f64 audio_lag_ms | u8 playing
// Times are each side's own monotonic clock in µs (lan_clock.h's ClockSample); the
// reply carries the request's t0 back, so the guest keeps nothing per request.
// Later bytes and newer versions are treated as the announcement's are.
namespace band3::lan {

inline constexpr uint16_t kDiscoveryPort = 9110;
inline constexpr uint32_t kMagic = 0x42334C4E;  // "B3LN"
inline constexpr uint8_t kVersion = 1;
// Longest name and build the packet carries; Encode cuts (on a UTF-8 character's
// boundary), Decode refuses a longer one
inline constexpr size_t kMaxName = 15, kMaxBuild = 47;
// Hosts listed at once: a LAN has a few, and anything on it can make up sessions
inline constexpr size_t kMaxHosts = 32;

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

inline constexpr uint32_t kClockMagic = 0x42334C43;  // "B3LC"

struct ClockRequest {
    int64_t t0 = 0;  // the guest sent it
};

struct ClockReply {
    int64_t t0 = 0;       // the request's
    int64_t t1 = 0;       // the host received it
    int64_t t2 = 0;       // the host replied
    HostSongTime host{};  // the host's latest song time
};

// The most a reply's song time (10^7 ms, 2.8 hours, either side of 0) and audio
// lag (a second) can be and still be a game's: past them it's refused, as a NaN or
// an infinity is, so nothing made up reaches the game's song time
inline constexpr double kMaxSongMs = 1.0e7, kMaxAudioLagMs = 1000.0;
// A reply counts only for a request sent this long ago at most
inline constexpr int64_t kReplyWithinUs = 1000000;

std::vector<uint8_t> EncodeClockRequest(const ClockRequest&);
std::vector<uint8_t> EncodeClockReply(const ClockReply&);
// nullopt: not that packet, or malformed; a reply also with a song time or audio
// lag past kMaxSongMs or kMaxAudioLagMs, or not finite
std::optional<ClockRequest> DecodeClockRequest(std::span<const uint8_t>);
std::optional<ClockReply> DecodeClockReply(std::span<const uint8_t>);
// Whether a reply carrying `t0` back answers a request this game sent under
// kReplyWithinUs before `received_us` (both its own clock): the guest keeps nothing
// per request, so a forged or long-delayed reply is told by its t0 alone
bool ReplyInTime(int64_t t0, int64_t received_us);

// 10/8, 172.16/12, 192.168/16, 100.64/10 (carrier-grade NAT, which Tailscale and
// the like also use), and 127/8 for a game on the same machine. Announcements only
// leave by interfaces with one of these, so a name isn't broadcast on a public one.
bool PrivateAddress(uint32_t address_network_order);

// Whether a datagram from `address_network_order`:`port` is taken at all, on the
// discovery socket or the clock socket, both bound to every interface: only from
// a private address (PrivateAddress), so an internet host can't put itself on the
// LAN list nor use the clock socket's replies, 4.5 times its requests' size, to
// flood a third party. Port 0 has nobody to answer.
bool AcceptDatagram(uint32_t address_network_order, uint16_t port);

// Where announcements go: 255.255.255.255, which leaves by the default route,
// when the default route's address (`default_route`, network order; 0 for none)
// is private, and the broadcast address of each other up interface whose own
// address is private. A network with a public address gets nothing. Windows
// lists no interfaces (LocalInterfaces), so there it's the default route alone.
// Empty: no private network, nothing announced.
std::vector<uint32_t> AnnounceTargets(std::span<const net::Interface> interfaces,
                                      uint32_t default_route);

// Text from the network made fit to show: control characters (C0, DEL, C1) dropped,
// each byte of broken UTF-8 a '?' (the game's fonts may have no U+FFFD).
std::string CleanText(std::string_view text);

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
    // Its name and build are cleaned (CleanText), as players see them. With kMaxHosts
    // listed, a new session is ignored until one expires.
    void Heard(const Announcement&, uint32_t address, std::chrono::steady_clock::time_point now);
    // Drops the expired; sorted by name (then session, so equal names keep their order)
    std::vector<HostEntry> Current(std::chrono::steady_clock::time_point now);

private:
    void DropExpired(std::chrono::steady_clock::time_point now);

    uint64_t own_session_;
    std::vector<HostEntry> hosts_;
};

// What the game says of itself, asked once a second while LAN Play runs.
struct GameInfo {
    bool online = false;   // the game's online socket is open (Play Online)
    bool in_song = false;
    uint8_t players = 0, max_players = 4;
    std::string name;      // player 1's profile
    uint16_t liveless_port = 9103;
};

// Why this game isn't announced now, kNone when it is. `setting` is
// lan_play_announce; `joined_other`, that it's in another game's band (JoinState);
// `private_network`, that AnnounceTargets has somewhere to send. The first that
// holds, in this order.
enum class Unannounced { kNone, kSettingOff, kOffline, kJoinedOther, kInSong, kBandFull, kNoPrivateNetwork };
Unannounced WhyUnannounced(const GameInfo& game, bool setting, bool joined_other,
                           bool private_network);
// The same in the log's words, or empty when it's announced
std::string WhyNotAnnouncing(const GameInfo& game, bool setting, bool joined_other,
                             bool private_network);

// Whether this game is in another game's band, which keeps it off the LAN list:
// from a join band3 saw it make (the LAN list, a Rooms code, Discord, the search's
// liveless_connect) until the game leaves online. Joining closes the game's online
// socket and opens it again at once, so only 3 s offline counts as leaving; a join
// made offline waits up to 30 s for the game to go online (liveless_join.h), so one
// never online after 40 s is forgotten.
class JoinState {
public:
    // A join to `address` (network order); `lan`, from the LAN list. Another note
    // of the same game (the search's stand-in resolving to it) keeps it a LAN guest.
    void Note(uint32_t address, bool lan, std::chrono::steady_clock::time_point now);
    // Each second, with whether the game's online socket is open
    void Update(bool online, std::chrono::steady_clock::time_point now);
    // The host turned the join away (the joiner's JoinResultMsg with an error):
    // no band was joined
    void Failed() { *this = JoinState{}; }

    bool Joined() const { return joined_; }
    // joined from the LAN list, and still in that band
    bool LanGuest() const { return joined_ && lan_; }
    uint32_t Address() const { return joined_ ? address_ : 0; }

private:
    bool joined_ = false, lan_ = false, seen_online_ = false;
    uint32_t address_ = 0;
    std::chrono::steady_clock::time_point noted_;
    std::optional<std::chrono::steady_clock::time_point> offline_since_;
};

// A LAN guest without a clock reply this long is as in stage 1: the host quit, or
// is unreachable, or its clock port is blocked, and the guest's players have their
// sound back within it
inline constexpr int64_t kHostQuietUs = 5000000;

// Why a LAN guest isn't listening to its host now, or empty when it is: muted, its
// song following the host's clock (lan_play.h). Not listening, it plays as in stage
// 1, its own sound and its own song clock. `lan_guest` is JoinState::LanGuest;
// `guest_audio`, lan_guest_audio; `host_clock_port`, from the host's announcement;
// `last_reply_us`, when its last clock reply came (nullopt before one), on the same
// clock as `now_us`; `refused_jump_ms`, this song's first jump the Follower wouldn't
// make (Follower::RefusedMs).
std::string WhyNotListening(bool lan_guest, bool guest_audio, uint16_t host_clock_port,
                            std::optional<int64_t> last_reply_us, int64_t now_us,
                            std::optional<double> refused_jump_ms);

// One log line a minute per sender, for datagrams on the discovery port that aren't
// announcements (another program's, a newer band3's). A flood of senders past
// kMaxSenders in a minute goes unlogged rather than growing the table.
class LogLimiter {
public:
    static constexpr size_t kMaxSenders = 64;
    bool Allow(uint32_t address, std::chrono::steady_clock::time_point now);

private:
    std::vector<std::pair<uint32_t, std::chrono::steady_clock::time_point>> logged_;
};

}  // namespace band3::lan
