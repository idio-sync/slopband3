#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "liveless_rooms.h"
#include "liveless_rooms_protocol.h"

// The connection to a Liveless Rooms server: log in for a code, answer its
// pings, ask it for the game a code belongs to, and hand on what it says. The
// game's side of it (the invite a join becomes, the NAT punch from the game's
// socket) is the caller's, through Callbacks; src/Hooks/liveless_rooms.cpp
// wires it to the game. Plain sockets, no SDK, so it builds and is tested off
// Windows too.
namespace band3::rooms {

// a network-order IPv4 address as a.b.c.d
inline std::string Ipv4Text(uint32_t address) {
    return std::to_string(address & 0xFF) + "." + std::to_string((address >> 8) & 0xFF) + "." +
           std::to_string((address >> 16) & 0xFF) + "." + std::to_string(address >> 24);
}

// The version band3's hello sends, as RB3Enhanced sends its own build: the
// project's GitHub name first, so a server's operator can tell band3 apart (and
// allow or refuse it) even when the hello's 47 characters cut the tag.
inline std::string HelloVersion(std::string_view build_tag) {
    return (std::string("idio-sync/band3 ") + std::string(build_tag)).substr(0, 47);
}

// A join code as the server keeps them, in upper case. Returns why `code`
// isn't one (1-8 letters and digits), or empty.
std::string NormalizeCode(std::string& code);

// Who logs in, and where to.
struct Config {
    std::string server;  // liveless_rooms_server as typed, host[:port], for messages
    // its host part, as typed: what's looked up, and what the login proof
    // signs, which the server checks against its own address
    std::string host;
    uint16_t port = kPort;
    std::string gamertag;  // up to 15 characters
    uint64_t xuid = 0;
    uint32_t local_ipv4 = 0;  // this PC's on its own network, for players behind the same router
    std::string version;
    std::string language = "eng";
    // How long Client waits before connecting again after a connection is
    // lost, one after another, the last one from then on; logging in starts
    // them over. Long enough apart that a server that's down isn't hammered by
    // every game waiting on it. Empty: never by itself.
    std::vector<std::chrono::milliseconds> retry_delays{std::chrono::seconds(5), std::chrono::seconds(10),
                                                        std::chrono::seconds(30), std::chrono::seconds(60)};
};

// The connection as far as it got. IPv4 addresses in network order.
struct ClientStatus {
    State state = State::kOff;
    std::string code;
    uint32_t public_ipv4 = 0;
    std::string error;
    std::string last_join_user;
    uint32_t last_join_ipv4 = 0;
    // seconds until Client connects again by itself, rounded up; 0 when it
    // isn't going to
    int retry_in_s = 0;
    // which connection this is since Start, from 1
    int attempt = 0;
    // the port check (liveless_rooms.h's PortCheck), the port it was of, and
    // whether the server said it does them; while one waits for its
    // datagram, the token that comes with it, and whether the datagram is to
    // be thrown away (the harness's closed port)
    PortCheck port_check = PortCheck::kNotChecked;
    uint16_t port_check_port = 0;
    bool port_check_supported = false;
    Token port_check_token{};
    bool port_check_drop = false;
    // when the last check was asked for, which the server allows one of a
    // half-minute
    std::chrono::steady_clock::time_point port_check_at{};
};

// What the server asks of the game, on the connection's thread.
struct Callbacks {
    // join the game at this address (the host's, port 9103); an error, or empty
    std::function<std::string(uint32_t ipv4)> on_join;
    // a player at this address is joining this game: open the way to them
    std::function<void(uint32_t ipv4)> on_nat_punch;
    // a line for the log
    std::function<void(const std::string& line)> log;
    // the port to have the server check while the game is online (its
    // online socket open) and the port can be checked (the router's been
    // asked to open it), 0 until then; asked every Tick
    std::function<uint16_t()> game_port;
};

// The protocol's side of a connection, without the socket: it's told what
// happened to the connection and what came in, and answers with the bytes to
// send. Not thread-safe; Client's thread owns one per connection.
class Session {
public:
    using Clock = std::chrono::steady_clock;
    // RB3Enhanced's: the server pings well within it
    static constexpr std::chrono::seconds kSilence{30};
    // A port check's datagram arriving later than this after asking is a
    // closed port.
    static constexpr std::chrono::seconds kProbeWait{3};
    // band3-rooms says it checks ports right after LoggedIn; a server that
    // hasn't by this long after doesn't.
    static constexpr std::chrono::seconds kFeaturesWait{2};
    // The server takes one check a connection per 30 s and ignores more,
    // which would look like a closed port; a second over, for the way there.
    static constexpr std::chrono::seconds kCheckEvery{31};

    Session(Config config, Callbacks callbacks);

    // the connection is up: what to send first (ClientHello)
    Bytes Connected(Clock::time_point now);
    // bytes from the server, in whatever pieces they came: what to send back
    Bytes Received(const uint8_t* data, size_t size, Clock::time_point now);
    // asks for the game with `code` (NormalizeCode's): the request, or nothing
    // when not logged in
    Bytes Join(const std::string& code);
    // the server closed the connection, or it broke
    void Closed();
    // the connection was never made: looking up or connecting failed
    void Failed(std::string error);
    // Time passing: a server silent too long, a port check whose datagram
    // didn't come. And the port checks to ask for, to send: one when the game
    // goes online (Callbacks::game_port), and RequestPortCheck's, once logged
    // in to a server that does them and kCheckEvery after the last.
    Bytes Tick(Clock::time_point now);
    // a check of the game's port, as soon as Tick can; `drop`: its datagram
    // is to be thrown away
    void RequestPortCheck(bool drop = false);
    // the datagram with `token` came in at `at`
    void ProbeArrived(const Token& token, Clock::time_point at);
    // whether the connection is done with, failed or disconnected, and should close
    bool Over() const { return status_.state == State::kFailed || status_.state == State::kDisconnected; }
    // Whether it's worth connecting again, once Over: a connection that was
    // logged in and went, or one that never reached a server. Not once the
    // server has had its say before logging in (turned the connection away,
    // refused the login, sent what isn't Rooms): asking again gets the same.
    bool Retry() const {
        return status_.state == State::kDisconnected || (status_.state == State::kFailed && !server_spoke_);
    }

    const ClientStatus& status() const { return status_; }

private:
    void Handle(const Frame& frame, Bytes& out);
    // the connection is lost: failed before logging in, disconnected after
    void Lose(const std::string& error);
    void Log(const std::string& line) const;

    Config config_;
    Callbacks callbacks_;
    ClientStatus status_;
    FrameReader reader_;
    Clock::time_point last_heard_{};
    // the code of the last join asked for, which a denial is about
    std::string joining_;
    // the server sent something: its hello, or bytes that aren't Rooms
    bool server_spoke_ = false;
    Clock::time_point logged_in_at_{};
    // the port checks: the game online at the last Tick; a check to ask for
    // (and whether its datagram goes unheard); when the one asked waits until
    bool online_ = false;
    bool want_check_ = false;
    bool want_drop_ = false;
    Clock::time_point check_deadline_{};
};

// A Session on a thread of its own, over TCP. Start connects and logs in, and
// when the connection is lost (Session::Retry) the thread connects again by
// itself after Config::retry_delays, a new Session each time; Start again
// connects at once. Everything here is safe from any thread; GetStatus and
// PublicAddress never wait on the connection.
class Client {
public:
    Client() = default;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() { Stop(); }

    // ends any connection there is, then starts a new one
    void Start(Config config, Callbacks callbacks);
    // ends the connection, or the wait to connect again, and waits for its
    // thread; the status stays as it was, but for retry_in_s, now 0
    void Stop();
    // asks for the game with `code`: an error, or empty once it's on its way
    std::string Join(std::string code);
    // checks the game's port again (Session::RequestPortCheck): an error, or
    // empty once it's on its way. The caller knows the game is online.
    std::string CheckPort(bool drop_probe = false);
    // whether `data` is the datagram the check waiting for one wants, which
    // the connection's thread then hears of (unless it's to be dropped)
    bool TakeProbe(const uint8_t* data, size_t size);
    ClientStatus GetStatus() const;
    // the server's view of this PC's address, 0 until logged in; kept through
    // the thread's own reconnects and Stop, 0 again at Start; never locks
    uint32_t PublicAddress() const { return public_ipv4_; }

private:
    void Run(Config config, Callbacks callbacks);
    // one connection, from looking the server up until it's over or stopped
    void Attempt(Session& session, const Config& config, const Callbacks& callbacks);
    // waits out `delay` with the status saying so; false if stopped
    bool Backoff(const Session& session, std::chrono::milliseconds delay);
    void Publish(const Session& session, int retry_in_s = 0);
    // the joins asked for since the thread last looked
    std::vector<std::string> TakeJoins();
    // whether CheckPort asked for a check since then (and its `drop_probe`),
    // and the port check datagrams TakeProbe found
    struct Probe {
        Token token;
        std::chrono::steady_clock::time_point at;
    };
    bool TakeCheckRequest(bool& drop);
    std::vector<Probe> TakeProbes();

    // Start and Stop, one at a time
    std::mutex control_mutex_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    // the thread's: which connection it's on, for the status
    int attempt_ = 0;
    mutable std::mutex mutex_;
    ClientStatus status_;
    std::vector<std::string> joins_;
    // CheckPort's, and the port check datagrams TakeProbe found, for the thread
    bool check_requested_ = false;
    bool check_drop_ = false;
    std::vector<Probe> probes_;
    std::atomic<uint32_t> public_ipv4_{0};
};

}  // namespace band3::rooms
