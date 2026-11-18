#include "lan_play.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <thread>
#include <rex/logging.h>
#include "broadcast_addresses.h"
#include "liveless_rooms_client.h"
#include "local_address.h"
#include "native_socket.h"
#include "src/build_tag.h"
#include "src/settings.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace band3::lan {

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t kNoSocket = INVALID_SOCKET;
void CloseSocket(socket_t s) { closesocket(s); }
#else
using socket_t = int;
constexpr socket_t kNoSocket = -1;
void CloseSocket(socket_t s) { close(s); }
#endif

constexpr auto kAnnounceEvery = 1s;
// this PC's address and other networks change rarely; asked again this often
constexpr auto kAddressesEvery = 10s;
// the longest a receive waits, so Stop is quick
constexpr int kWaitMs = 100;

// leaked, so a thread still running as band3 closes never touches a destroyed object
struct State {
    std::mutex mutex;
    std::function<GameInfo()> game_info;
    uint64_t session = 0;
    std::optional<HostList> hosts;
    JoinState join;
    LogLimiter bad_datagrams;
    // read each frame by band_size.h, without the lock
    std::atomic<bool> running{false};
    bool announcing = false;
    std::string error;
    std::atomic<bool> stopping{false};
    std::thread thread;
    socket_t discovery = kNoSocket;
    socket_t clock = kNoSocket;
    std::atomic<uint16_t> clock_port{0};
};

State& TheState() {
    static State* state = new State;
    return *state;
}

// a random session, so two games on one PC (one address) are told apart and a
// game drops its own announcement heard back
uint64_t NewSession() {
    std::random_device device;
    const uint64_t time = static_cast<uint64_t>(Clock::now().time_since_epoch().count());
    std::mt19937_64 random((static_cast<uint64_t>(device()) << 32) ^ device() ^ time);
    uint64_t session = 0;
    while (session == 0) session = random();
    return session;
}

uint16_t NetworkPort(uint16_t port) { return htons(port); }

// UDP on 0.0.0.0:port: the discovery port shared with the other band3s on this
// PC (each hears every broadcast), or an ephemeral one (port 0) for the clock
socket_t OpenUdp(uint16_t port, bool shared) {
    socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return s;
    const int on = 1;
    const auto* value = reinterpret_cast<const char*>(&on);
    if (shared) {
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, value, sizeof(on));
#ifdef SO_REUSEPORT
        setsockopt(s, SOL_SOCKET, SO_REUSEPORT, value, sizeof(on));
#endif
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, value, sizeof(on));
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = NetworkPort(port);
    if (bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
        CloseSocket(s);
        return kNoSocket;
    }
    return s;
}

// this PC's address on the network, network order; 0 for none
uint32_t OwnAddress() {
    const std::string text = net::LocalAddress();
    in_addr address{};
    if (text.empty() || inet_pton(AF_INET, text.c_str(), &address) != 1) return 0;
    return address.s_addr;
}

struct Targets {
    bool private_address = false;
    std::vector<uint32_t> broadcasts;
};

Targets FindTargets() {
    Targets targets;
    targets.private_address = PrivateAddress(OwnAddress());
    targets.broadcasts.push_back(htonl(INADDR_BROADCAST));
    for (const uint32_t other : net::OtherNetworkBroadcasts()) {
        if (std::find(targets.broadcasts.begin(), targets.broadcasts.end(), other) ==
            targets.broadcasts.end()) {
            targets.broadcasts.push_back(other);
        }
    }
    return targets;
}

void Announce(State& state, socket_t s, const GameInfo& game, const std::vector<uint32_t>& to) {
    Announcement a;
    a.session = state.session;
    a.name = game.name;
    a.liveless_port = game.liveless_port;
    a.clock_port = state.clock_port;
    a.build = BuildTag();
    a.players = game.players;
    a.max_players = game.max_players;
    const std::vector<uint8_t> packet = Encode(a);
    // a send that fails (a network gone) would fail each second: not logged
    for (const uint32_t address : to) {
        net::SendTo(static_cast<uint64_t>(s), packet.data(), packet.size(), address,
                    NetworkPort(kDiscoveryPort));
    }
}

void Hear(State& state, socket_t s, int wait_ms) {
    std::array<uint8_t, 512> buffer{};
    for (int i = 0; i < 64; i++) {
        uint32_t address = 0;
        uint16_t port = 0;
        const int size = net::ReceiveFrom(static_cast<uint64_t>(s), buffer.data(), buffer.size(),
                                          address, port, wait_ms);
        if (size < 0) return;
        wait_ms = 0;
        const auto now = Clock::now();
        const auto a = Decode(std::span<const uint8_t>(buffer.data(), static_cast<size_t>(size)));
        std::lock_guard lock(state.mutex);
        if (a) {
            state.hosts->Heard(*a, address, now);
        } else if (state.bad_datagrams.Allow(address, now)) {
            REXLOG_INFO("lan: ignoring a {}-byte datagram on port {} from {} that isn't a band3 "
                        "announcement (or is a newer band3's)",
                        size, kDiscoveryPort, rooms::Ipv4Text(address));
        }
    }
}

// the clock channel is a later stage's: what arrives on it now is dropped, so
// it doesn't fill the socket's buffer
void Drain(socket_t s) {
    std::array<uint8_t, 512> buffer{};
    for (int i = 0; i < 64; i++) {
        uint32_t address = 0;
        uint16_t port = 0;
        if (net::ReceiveFrom(static_cast<uint64_t>(s), buffer.data(), buffer.size(), address, port,
                             0) < 0) {
            return;
        }
    }
}

void Run() {
    State& state = TheState();
    const bool setting = settings::Startup().lan_play_announce;
    Targets targets;
    auto next_targets = Clock::now();
    auto next_announce = Clock::now();
    std::string logged_reason = "(none yet)";
    while (!state.stopping) {
        const auto now = Clock::now();
        if (now >= next_targets) {
            targets = FindTargets();
            next_targets = now + kAddressesEvery;
        }
        if (now >= next_announce) {
            next_announce = now + kAnnounceEvery;
            const GameInfo game = state.game_info();
            std::string reason;
            {
                std::lock_guard lock(state.mutex);
                state.join.Update(game.online, now);
                reason = WhyNotAnnouncing(game, setting, state.join.Joined(),
                                          targets.private_address);
                state.announcing = reason.empty();
            }
            if (reason.empty()) Announce(state, state.discovery, game, targets.broadcasts);
            // a change of reason is logged once, as Discord's joinability is
            if (reason != logged_reason) {
                if (reason.empty()) {
                    REXLOG_INFO("lan: announcing this game as {} ({} of {} players, port {})",
                                game.name, game.players, game.max_players, game.liveless_port);
                } else {
                    REXLOG_INFO("lan: not announcing this game: {}", reason);
                }
                logged_reason = reason;
            }
        }
        Hear(state, state.discovery, kWaitMs);
        if (state.clock != kNoSocket) Drain(state.clock);
    }
}

}  // namespace

void Start(std::function<GameInfo()> game_info) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    if (state.running || state.thread.joinable()) return;
    // Winsock counts startups, so this one is harmless if the SDK's came first
    // (ResolveIPv4 makes it)
    net::ResolveIPv4("127.0.0.1");
    state.discovery = OpenUdp(kDiscoveryPort, true);
    if (state.discovery == kNoSocket) {
        state.error = "UDP port " + std::to_string(kDiscoveryPort) + " couldn't be opened (error " +
                      std::to_string(net::LastSocketError()) + ")";
        REXLOG_WARN("lan: LAN Play is off: {}", state.error);
        return;
    }
    state.clock = OpenUdp(0, false);
    uint16_t port = 0;
    uint32_t address = 0;
    if (state.clock != kNoSocket &&
        net::BoundAddress(static_cast<uint64_t>(state.clock), port, address)) {
        state.clock_port = ntohs(port);
    }
    state.session = NewSession();
    state.hosts.emplace(state.session);
    state.game_info = std::move(game_info);
    state.running = true;
    state.stopping = false;
    state.thread = std::thread(Run);
    REXLOG_INFO("lan: listening for band3 games on UDP {}, clock on {}", kDiscoveryPort,
                state.clock_port.load());
}

void Stop() {
    State& state = TheState();
    std::thread thread;
    {
        std::lock_guard lock(state.mutex);
        state.stopping = true;
        thread = std::move(state.thread);
    }
    if (thread.joinable()) thread.join();
    std::lock_guard lock(state.mutex);
    if (state.discovery != kNoSocket) CloseSocket(state.discovery);
    if (state.clock != kNoSocket) CloseSocket(state.clock);
    state.discovery = state.clock = kNoSocket;
    state.clock_port = 0;
    state.running = false;
    state.announcing = false;
}

bool Running() { return TheState().running; }

Status GetStatus() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    Status status;
    status.running = state.running;
    status.error = state.error;
    if (!state.running) return status;
    status.announcing = state.announcing;
    status.hosts = state.hosts->Current(Clock::now());
    status.joined_other = state.join.Joined();
    status.joined_address = state.join.Address();
    return status;
}

bool IsLanGuest() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    return state.join.LanGuest();
}

uint16_t ClockPort() { return TheState().clock_port; }

void NoteJoinedOther(uint32_t address) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    const bool was = state.join.Joined() && state.join.Address() == address;
    state.join.Note(address, false, Clock::now());
    if (!was) REXLOG_INFO("lan: this game joined {}'s band, so it isn't announced", rooms::Ipv4Text(address));
}

void NoteJoinFailed() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!state.join.Joined()) return;
    REXLOG_INFO("lan: the join to {} was turned away", rooms::Ipv4Text(state.join.Address()));
    state.join.Failed();
}

std::optional<HostEntry> FindHost(uint64_t session) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!state.running) return std::nullopt;
    for (const HostEntry& host : state.hosts->Current(Clock::now())) {
        if (host.announcement.session == session) return host;
    }
    return std::nullopt;
}

void NoteLanJoin(uint32_t address) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    state.join.Note(address, true, Clock::now());
}

}  // namespace band3::lan
