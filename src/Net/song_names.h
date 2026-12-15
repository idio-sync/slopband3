#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "liveless_rooms_protocol.h"

// Song names for the GoCentral server's status page: GoCentral keeps scores
// under numeric song IDs only, so a page can name the disc's songs from a list
// but not DLC, Rock Band Network songs or customs. band3 tells the band3-rooms
// at the GoCentral server's host name the title and artist of each song it
// uploads a score for (rooms::SongName), on a connection of its own: hello,
// the names, hang up. No login, so no code and no name is registered, and
// Rooms needn't be on. A server that doesn't say it takes names (another Rooms
// server, an older band3-rooms, one with song names off, or no Rooms server at
// all) is sent nothing. Plain sockets, no SDK, so it's tested off Windows too.
namespace band3::song_names {

using rooms::Bytes;
using rooms::SongName;

enum class Outcome {
    kPending,
    // the names went
    kSent,
    // the server answered but doesn't take names, or turned this band3 away
    kNotTaken,
    // no connection, or it broke before the names went
    kFailed,
};

// One report's side of the protocol, without the socket: it's told what
// happened and what came in, and answers with the bytes to send.
class ReportSession {
public:
    using Clock = std::chrono::steady_clock;
    // the hello's answer, as long as the Rooms client waits for a connection
    static constexpr std::chrono::seconds kAnswerWait{4};
    // band3-rooms sends ServerInfo a frame gap (200 ms) after its hello; a
    // server that hasn't by this long after doesn't
    static constexpr std::chrono::milliseconds kInfoWait{1500};

    // `version` is the hello's ("idio-sync/band3 <tag>"): band3-rooms tells
    // only band3 what it takes
    ReportSession(std::string version, std::vector<SongName> names);

    // connected: what to send (the hello)
    Bytes Connected(Clock::time_point now);
    // bytes from the server, in whatever pieces they came: what to send back
    // (the names, once the server says it takes them)
    Bytes Received(const uint8_t* data, size_t size, Clock::time_point now);
    // time passing: an answer that never came
    Bytes Tick(Clock::time_point now);
    // the server closed the connection, or it broke
    void Closed();
    // the connection was never made
    void Failed(std::string error);

    bool Over() const { return outcome_ != Outcome::kPending; }
    Outcome outcome() const { return outcome_; }
    const std::string& error() const { return error_; }

private:
    enum class Step { kHello, kInfo };
    std::string version_;
    std::vector<SongName> names_;
    rooms::FrameReader reader_;
    Step step_ = Step::kHello;
    Clock::time_point hello_at_{};
    Clock::time_point info_by_{};
    Outcome outcome_ = Outcome::kPending;
    std::string error_;
};

struct Result {
    Outcome outcome = Outcome::kFailed;
    std::string error;
};

// Runs one report on this thread, from looking `host` up to hanging up: a few
// seconds at most.
Result Report(const std::string& host, uint16_t port, const std::string& version, std::vector<SongName> names);

// Which names go when, without a thread or a clock of its own: names are
// gathered for kBatchDelay so a setlist's go together, each ID goes once per
// run of band3, a failed report is tried again kRetryDelay on (kTries in all),
// and a server that doesn't take names is asked no more.
class Queue {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds kBatchDelay{5};
    static constexpr std::chrono::seconds kRetryDelay{60};
    static constexpr int kTries = 3;
    // band3-rooms takes 64 names a connection
    static constexpr size_t kMaxBatch = 64;

    void Add(SongName name, Clock::time_point now);
    // the names to send now, if any are due (and none are on their way)
    std::optional<std::vector<SongName>> TakeDue(Clock::time_point now);
    // how the names TakeDue gave went
    void Finish(Outcome outcome, Clock::time_point now);
    // when TakeDue next has names, if ever
    std::optional<Clock::time_point> NextDue() const;
    bool NotTaken() const { return not_taken_; }

private:
    std::deque<SongName> waiting_;
    std::vector<SongName> sending_;
    std::set<uint32_t> sent_;
    std::optional<Clock::time_point> due_;
    int tries_ = 0;
    bool not_taken_ = false;
};

// The queue on a thread of its own, reporting to `host` (the GoCentral
// server's host name) on `port`. Start once; Add from any thread.
void Start(std::string host, uint16_t port, std::string version, std::function<void(const std::string&)> log);
void Add(SongName name);
bool Started();

}  // namespace band3::song_names
