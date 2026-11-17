#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "liveless_rooms_protocol.h"

// Settings' Test connection for the Rooms server (liveless_rooms_server): a
// connection of its own, apart from the Rooms client's, that says hello as
// band3 does and never logs in, so it registers no name and takes no code.
// It times round trips (the connect, the hello, and band3-rooms' echoes) and
// learns band3-rooms' version from the ServerInfo it sends after the hello.
// Another Rooms server (RBEnhanced's, band3-rooms before 0.3.0) says nothing
// after its hello, and is never sent an echo: the connect and the hello are
// its ping. Plain sockets, no SDK, so the launcher can run it too.
namespace band3::rooms {

struct ServerCheck {
    enum class State {
        kIdle,
        kChecking,
        // it answered: the ping, and its version when it said
        kReachable,
        // it didn't, or turned band3 away: `error`
        kFailed,
    };
    State state = State::kIdle;
    // liveless_rooms_server as typed, and the address it was found at (a.b.c.d:port)
    std::string server;
    std::string address;
    // band3-rooms' version ("v0.3.0", or "dev-1a2b3c4"), empty when the
    // server didn't say: an older band3-rooms, or another Rooms server
    std::string version;
    bool told_version = false;
    uint32_t features = 0;
    // the round trips' median, fastest and slowest, in milliseconds, and how many
    double ping_ms = 0;
    double ping_min_ms = 0;
    double ping_max_ms = 0;
    int round_trips = 0;
    std::string error;
};

// The check's side of the protocol, without the socket: it's told what
// happened and what came in, and answers with the bytes to send.
class CheckSession {
public:
    using Clock = std::chrono::steady_clock;
    // the hello's answer, as long as the Rooms client waits for a connection
    static constexpr std::chrono::seconds kAnswerWait{4};
    // band3-rooms sends ServerInfo a frame gap (200 ms) after its hello; a
    // server that hasn't by this long after doesn't
    static constexpr std::chrono::milliseconds kInfoWait{1500};
    // band3-rooms sends one game's frames 200 ms apart, so an echo asked for
    // sooner after the last answer would be held back and time long
    static constexpr std::chrono::milliseconds kEchoGap{250};
    static constexpr std::chrono::seconds kEchoWait{2};
    static constexpr int kEchoes = 4;

    // `version` is the hello's, band3's "idio-sync/band3 <tag>" as the Rooms
    // client sends it, so the server takes or refuses it as it would the game
    CheckSession(std::string server, std::string version);

    // connected, `took` after asking to: what to send (the hello)
    Bytes Connected(Clock::duration took, Clock::time_point now);
    // bytes from the server, in whatever pieces they came: what to send back
    Bytes Received(const uint8_t* data, size_t size, Clock::time_point now);
    // time passing: an echo that's due, an answer that never came
    Bytes Tick(Clock::time_point now);
    // the server closed the connection, or it broke
    void Closed();
    // the connection was never made
    void Failed(std::string error);
    bool Over() const { return result_.state != ServerCheck::State::kChecking; }
    const ServerCheck& result() const { return result_; }

private:
    void Handle(const Frame& frame, Clock::time_point now, Bytes& out);
    void Time(Clock::duration round_trip);
    // reachable, with the round trips timed so far
    void Finish();

    enum class Step { kHello, kInfo, kEchoGap, kEcho };
    ServerCheck result_;
    std::string version_;
    FrameReader reader_;
    Step step_ = Step::kHello;
    // when the hello or the echo waiting went, or when the next echo goes
    Clock::time_point at_{};
    Clock::time_point info_by_{};
    uint32_t sequence_ = 0;
    int echoes_ = 0;
    std::vector<double> round_trips_ms_;
};

// Runs a check on this thread, from looking `server` (host or host:port) up to
// the last echo: a few seconds at most. `stopped` is asked every few
// milliseconds, and ends it early with the result so far.
ServerCheck RunServerCheck(const std::string& server, const std::string& version,
                           const std::function<bool()>& stopped = [] { return false; });

// Starts a check of `server` on a thread of its own, saying hello with
// `version`; one already going is left for this one, its result dropped.
void StartServerCheck(std::string server, std::string version);
ServerCheck CurrentServerCheck();

// The check in a few words for a settings row: "Test", "Testing...",
// "34 ms, v0.3.0", "No connection"
std::string ServerCheckValue(const ServerCheck& check);
// what it found, in a sentence or two, for the detail panel; empty while idle
std::string ServerCheckDetail(const ServerCheck& check);

}  // namespace band3::rooms
