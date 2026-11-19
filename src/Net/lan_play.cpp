#include "lan_play.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <thread>
#include <rex/logging/logger.h>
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
// a LAN guest asks its host the time this often
constexpr auto kAskEvery = 100ms;
// no reply for this long: the host's song time is stale
constexpr int64_t kStaleUs = 2000000;
// a song time not published for this long: the song's frames stopped (paused, or
// over), so it isn't playing, whatever the last frame said
constexpr int64_t kFreshUs = 250000;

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
    // why not, and the name it goes by, for the LAN list's top line
    Unannounced unannounced = Unannounced::kOffline;
    std::string name;
    std::string error;
    std::atomic<bool> stopping{false};
    std::thread thread;
    socket_t discovery = kNoSocket;
    socket_t clock = kNoSocket;
    std::atomic<uint16_t> clock_port{0};

    // The clock channel, under the mutex: the service thread answers and asks,
    // the game thread's SongFrame publishes and follows.
    // This game's own song time, for its guests (playing false before a song)
    HostSongTime own{};
    // lan_guest_audio: a LAN guest playing its own audio follows nobody
    bool guest_audio = false;
    // a LAN guest's host's clock port, from its announcement (host order), and
    // the host the estimate is of, so another host's starts it over
    uint16_t host_clock_port = 0;
    uint32_t asked_address = 0;
    uint16_t asked_port = 0;
    ClockEstimate estimate;
    std::optional<HostSongTime> host_time;
    std::optional<int64_t> last_reply_us;
    // the follower, whose correction the hook adds to the game's song time
    Follower follower{Follower::kLanGuestSlew, Follower::kLanGuestJumpHoldMs,
                      Follower::kLanGuestMaxFirstJumpMs};
    // a LAN guest listening to its host now (WhyNotListening): muted, its song
    // following the host's clock; and why not, as last logged
    bool listening = false;
    std::string listen_reason = "this game isn't a LAN guest";
    WindowMean error_mean;
    double correction_ms = 0;
    std::optional<double> start_skew_ms;
    bool frame_playing = false;
    // the last frame's song time, which tells a restart and a stall
    double last_song_ms = -1;
    int64_t last_frame_us = 0;
    bool last_playing = false;
    // the frame the song clock last moved on, while it stands still (playing)
    std::optional<int64_t> still_since_us;
    // the song's log line is out
    bool song_logged = false;

    // MuteGuest, for the audio thread without the lock: `listening`, as
    // UpdateListening keeps it
    std::atomic<bool> mute_guest{false};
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

// the address this PC's default route leaves from, network order; 0 for none
uint32_t DefaultRoute() {
    const std::string text = net::DefaultRouteAddress();
    in_addr address{};
    if (text.empty() || inet_pton(AF_INET, text.c_str(), &address) != 1) return 0;
    return address.s_addr;
}

// the private networks' broadcasts only (AnnounceTargets)
std::vector<uint32_t> FindTargets() {
    return AnnounceTargets(net::LocalInterfaces(), DefaultRoute());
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
        // the socket takes any address; a game listed from the internet isn't the LAN's
        if (!AcceptDatagram(address, port)) {
            std::lock_guard lock(state.mutex);
            if (state.bad_datagrams.Allow(address, now)) {
                REXLOG_INFO("lan: ignoring a datagram on port {} from {}, which isn't a private "
                            "address",
                            kDiscoveryPort, rooms::Ipv4Text(address));
            }
            continue;
        }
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

// a LAN guest asking its host the time, and running its follower on the answers
// (under the mutex); it listens to the host only while they come (`listening`)
bool Asking(const State& state) {
    return state.join.LanGuest() && !state.guest_audio && state.host_clock_port != 0;
}

// After anything that changes the join, a reply, the follower's refusal, and in
// time's passing, at least each kWaitMs (under the mutex): whether this game is
// listening to its host, each change of why logged once
void UpdateListening(State& state, int64_t now_us) {
    std::string reason = WhyNotListening(state.running && state.join.LanGuest(), state.guest_audio,
                                         state.host_clock_port, state.last_reply_us, now_us,
                                         state.follower.RefusedMs());
    state.listening = reason.empty();
    state.mute_guest = state.listening;
    if (reason == state.listen_reason) return;
    if (reason.empty()) {
        REXLOG_INFO("lan: listening to the host: this game's sound muted, its song following the "
                    "host's clock");
    } else {
        REXLOG_INFO("lan: {}: not following the host, playing this game's own sound", reason);
    }
    state.listen_reason = std::move(reason);
}

bool Stale(const State& state, int64_t now_us) {
    return !state.last_reply_us || now_us - *state.last_reply_us > kStaleUs;
}

// A LAN guest's: asks its host's clock socket the time. False when it isn't one.
bool AskTime(State& state, socket_t s) {
    uint32_t address = 0;
    uint16_t port = 0;
    {
        std::lock_guard lock(state.mutex);
        if (!Asking(state)) return false;
        address = state.join.Address();
        port = state.host_clock_port;
        if (address != state.asked_address || port != state.asked_port) {
            // another host's clock: what was known of the last one doesn't hold
            state.estimate = ClockEstimate{};
            state.host_time.reset();
            state.last_reply_us.reset();
            state.asked_address = address;
            state.asked_port = port;
        }
    }
    const std::vector<uint8_t> packet = EncodeClockRequest({NowUs()});
    // a send that fails (the network gone) shows as stale
    net::SendTo(static_cast<uint64_t>(s), packet.data(), packet.size(), address,
                NetworkPort(port));
    return true;
}

// Answers every request from a private address with this game's song time, and
// takes the replies to this game's own requests from its host, sent in the last
// second. Anything else is dropped, unlogged: a reply is 4.5 times a request, so
// answering the internet would make this a flood's amplifier.
void ServeClock(State& state, socket_t s) {
    std::array<uint8_t, 128> buffer{};
    for (int i = 0; i < 64; i++) {
        uint32_t address = 0;
        uint16_t port = 0;
        const int size = net::ReceiveFrom(static_cast<uint64_t>(s), buffer.data(), buffer.size(),
                                          address, port, 0);
        if (size < 0) return;
        if (!AcceptDatagram(address, port)) continue;
        const int64_t received = NowUs();
        const std::span<const uint8_t> packet(buffer.data(), static_cast<size_t>(size));
        if (const std::optional<ClockRequest> request = DecodeClockRequest(packet)) {
            ClockReply reply;
            reply.t0 = request->t0;
            reply.t1 = received;
            {
                std::lock_guard lock(state.mutex);
                reply.host = state.own;
            }
            reply.t2 = NowUs();
            if (reply.t2 - reply.host.host_us > kFreshUs) reply.host.playing = false;
            const std::vector<uint8_t> out = EncodeClockReply(reply);
            net::SendTo(static_cast<uint64_t>(s), out.data(), out.size(), address, port);
            continue;
        }
        // DecodeClockReply refuses a song time or audio lag no game has
        const std::optional<ClockReply> reply = DecodeClockReply(packet);
        if (!reply || !ReplyInTime(reply->t0, received)) continue;
        std::lock_guard lock(state.mutex);
        // only the host this game asks
        if (address != state.asked_address || port != NetworkPort(state.asked_port)) continue;
        state.estimate.Add({reply->t0, reply->t1, reply->t2, received});
        state.host_time = reply->host;
        state.last_reply_us = received;
        UpdateListening(state, received);
    }
}

// the song's line in the log, once, at its end (under the mutex)
void LogSong(State& state) {
    if (!Asking(state) || state.song_logged) return;
    state.song_logged = true;
    if (state.follower.Jumps() == 0) {
        if (const std::optional<double> refused = state.follower.RefusedMs()) {
            REXLOG_INFO("lan: song clock never followed the host (its song was {:.1f} s away)",
                        std::abs(*refused) / 1000.0);
        } else {
            REXLOG_INFO("lan: song clock never followed the host ({})",
                        state.last_reply_us ? "the host's song wasn't playing" : "no reply from it");
        }
        return;
    }
    REXLOG_INFO("lan: song clock worst {:.1f} ms, {} jumps, rtt {} us, start skew {:.1f} ms",
                state.error_mean.WorstAbs(), state.follower.Jumps(),
                state.estimate.RoundTripUs().value_or(-1), state.start_skew_ms.value_or(0.0));
}

void ResetSong(State& state) {
    state.follower.Reset();
    state.error_mean.Reset();
    state.correction_ms = 0;
    state.start_skew_ms.reset();
    state.frame_playing = false;
    state.last_song_ms = -1;
    state.last_playing = false;
    state.still_since_us.reset();
    state.song_logged = false;
}

// A song clock standing still while its frames run on (an audio device stall: the
// song time follows the audio played) for this long is logged, on any game, so a
// guest's jumps can be laid beside its host's stalls and its own
constexpr int64_t kStillLoggedUs = 300000;

// each frame, before last_song_ms moves on (under the mutex)
void NoteStill(State& state, int64_t now_us, double song_ms, bool playing) {
    if (!playing || !state.last_playing) {
        state.still_since_us.reset();
        return;
    }
    // a frame is 15-35 ms of song; under 1 ms is standing still
    if (song_ms - state.last_song_ms < 1.0) {
        if (!state.still_since_us) state.still_since_us = state.last_frame_us;
        return;
    }
    if (state.still_since_us && now_us - *state.still_since_us >= kStillLoggedUs) {
        REXLOG_INFO("lan: the song clock stood still for {} ms at song time {:.0f} ms",
                    (now_us - *state.still_since_us) / 1000, state.last_song_ms);
    }
    state.still_since_us.reset();
}

void Run() {
    State& state = TheState();
    const bool setting = settings::Startup().lan_play_announce;
    std::vector<uint32_t> targets;
    auto next_targets = Clock::now();
    auto next_announce = Clock::now();
    auto next_ask = Clock::now();
    std::string logged_reason = "(none yet)";
    while (!state.stopping) {
        const auto now = Clock::now();
        // a guest's request each kAskEvery; the wait below ends in time for the next
        int wait_ms = kWaitMs;
        if (state.clock != kNoSocket) {
            if (now >= next_ask) {
                next_ask = now + kAskEvery;
                if (!AskTime(state, state.clock)) next_ask = now + 1s;
            }
            const auto until = std::chrono::ceil<std::chrono::milliseconds>(next_ask - now);
            wait_ms = static_cast<int>(std::clamp<int64_t>(until.count(), 0, kWaitMs));
        }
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
                UpdateListening(state, NowUs());
                reason = WhyNotAnnouncing(game, setting, state.join.Joined(),
                                          !targets.empty());
                state.announcing = reason.empty();
                state.unannounced = WhyUnannounced(game, setting, state.join.Joined(),
                                                   !targets.empty());
                state.name = game.name;
            }
            if (reason.empty()) Announce(state, state.discovery, game, targets);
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
        // on both sockets at once, so a clock request is answered as it comes and
        // its timestamps aren't held behind the discovery socket's wait
        const uint64_t sockets[] = {static_cast<uint64_t>(state.discovery),
                                    static_cast<uint64_t>(state.clock)};
        net::WaitReadable(sockets, state.clock != kNoSocket ? 2 : 1, wait_ms);
        if (state.clock != kNoSocket) ServeClock(state, state.clock);
        Hear(state, state.discovery, 0);
        // a host gone quiet: no reply ends the listening, only time does
        std::lock_guard lock(state.mutex);
        UpdateListening(state, NowUs());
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
    state.guest_audio = settings::Startup().lan_guest_audio;
    state.game_info = std::move(game_info);
    state.running = true;
    UpdateListening(state, NowUs());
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
    state.unannounced = Unannounced::kOffline;
    UpdateListening(state, NowUs());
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
    status.unannounced = state.unannounced;
    status.name = state.name;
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
    UpdateListening(state, NowUs());
    if (!was) REXLOG_INFO("lan: this game joined {}'s band, so it isn't announced", rooms::Ipv4Text(address));
}

void NoteJoinFailed() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!state.join.Joined()) return;
    REXLOG_INFO("lan: the join to {} was turned away", rooms::Ipv4Text(state.join.Address()));
    state.join.Failed();
    UpdateListening(state, NowUs());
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

void NoteLanJoin(uint32_t address, uint16_t clock_port) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    state.join.Note(address, true, Clock::now());
    state.host_clock_port = clock_port;
    UpdateListening(state, NowUs());
}

int64_t NowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               Clock::now().time_since_epoch())
        .count();
}

double Correction() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    // held through a pause or a host quiet under kHostQuietUs, so the picture doesn't
    // move and come back; a guest not listening runs on its own clock
    return state.listening && state.follower.Jumps() > 0 ? state.correction_ms : 0.0;
}

bool MuteGuest() { return TheState().mute_guest; }

void SongFrame(int64_t now_us, double song_ms, bool playing, double audio_lag_ms) {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    state.own = {now_us, song_ms, playing, audio_lag_ms};
    // a restart: the song time back before its audio, after it had played
    if (state.last_song_ms >= 1000.0 && song_ms < 0.0) {
        LogSong(state);
        ResetSong(state);
    }
    NoteStill(state, now_us, song_ms, playing);
    state.last_song_ms = song_ms;
    state.last_frame_us = now_us;
    state.last_playing = playing;
    if (!Asking(state)) {
        state.frame_playing = false;
        UpdateListening(state, now_us);
        return;
    }
    const std::optional<int64_t> offset = state.estimate.OffsetUs();
    HostSongTime host = state.host_time.value_or(HostSongTime{});
    // nothing known of the host's clock, or nothing lately: hold
    if (!offset || Stale(state, now_us)) host.playing = false;
    const int jumps = state.follower.Jumps();
    const double before = state.correction_ms;
    // fed the song time as the game has it, without the correction (the hook adds
    // it to the de-jitter's output, not its input)
    state.correction_ms = state.follower.Update(now_us, song_ms, playing, host,
                                                offset.value_or(0), audio_lag_ms);
    // the first jump's size is how far apart the songs started
    if (jumps == 0 && state.follower.Jumps() > 0) state.start_skew_ms = -state.correction_ms;
    if (jumps > 0 && state.follower.Jumps() > jumps) {
        REXLOG_INFO("lan: song clock jumped {:+.1f} ms at song time {:.0f} ms, over {:.0f} ms "
                    "off for {:.0f} ms",
                    state.correction_ms - before, song_ms, Follower::kJumpMs,
                    Follower::kLanGuestJumpHoldMs);
    }
    // a first jump refused (another song's clock) ends the listening at once
    UpdateListening(state, now_us);
    state.frame_playing =
        state.listening && playing && host.playing && state.follower.Jumps() > 0;
    if (state.frame_playing) state.error_mean.Add(now_us, state.follower.ErrorMs());
}

void SongStarted() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    ResetSong(state);
    state.own.playing = false;
    // a new song: a refused first jump is the last song's
    UpdateListening(state, NowUs());
}

void SongCompleted() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    LogSong(state);
}

void SongEnded() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    LogSong(state);
    state.own.playing = false;
    // the rest stays for the harness to read, until the next song
    state.frame_playing = false;
}

ClockStatus GetClockStatus() {
    State& state = TheState();
    std::lock_guard lock(state.mutex);
    ClockStatus status;
    status.following = state.listening;
    if (!status.following) {
        status.why_not = state.listen_reason;
        return status;
    }
    const int64_t now_us = NowUs();
    status.offset_us = state.estimate.OffsetUs();
    status.rtt_us = state.estimate.RoundTripUs();
    status.error_ms = state.error_mean.Last().value_or(0.0);
    status.worst_ms = state.error_mean.WorstAbs();
    status.jumps = state.follower.Jumps();
    status.stale = Stale(state, now_us);
    status.playing = state.frame_playing && now_us - state.own.host_us <= kFreshUs;
    status.correction_ms = state.correction_ms;
    status.start_skew_ms = state.start_skew_ms;
    return status;
}

}  // namespace band3::lan
