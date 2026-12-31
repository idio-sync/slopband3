#pragma once
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "party_api.h"

// The guests' page online (party_online): band3's server has the same page at
// https://<server>/p/<code>, for phones that aren't on the PC's network
// (band3-party, in the band3-rooms repository). band3 makes every connection
// itself, so there's no port to open. It opens the party there, sends what the
// pages show when that changes, and keeps a request waiting for what guests ask
// for, which goes through Party::Call as a call from the page here does.
//
// Two threads run it, party.cpp's: one steps Calls, the other States. Apart
// from the network and the game, so it can be unit tested.

namespace band3::party_queue {

class Relay {
public:
    using Clock = std::chrono::steady_clock;

    struct Request {
        std::string path;  // after the server's address
        std::string body;  // JSON
        std::vector<std::string> headers;
        int timeout_ms = 15000;
    };
    struct Answer {
        int status = 0;  // 0 without one
        std::string body;
        std::string error;  // why there was none
    };
    struct Config {
        bool on = false;
        std::string server;  // "https://rockband.idiosynchronic.com/p"
        std::string key;     // for a server that isn't open to everyone
        bool operator==(const Config&) const = default;
    };
    // Any thread. `send` takes as long as the network does; the rest are quick.
    struct Ports {
        std::function<Answer(const std::string& url, const Request&)> send;
        std::function<Config()> config;
        std::function<OnlineState()> state;
        std::function<std::vector<std::pair<std::string, std::string>>()> guests;
        std::function<std::shared_ptr<const std::string>()> songs;
        // a guest's call: its JSON and their phone's ID, for band3's JSON
        std::function<std::string(const std::string& body, const std::string& device)> call;
    };

    explicit Relay(Ports ports) : ports_(std::move(ports)) {}

    // Opens the party when it isn't, or waits for guests to ask for something
    // and answers them. Returns how long to leave it before the next.
    std::chrono::milliseconds Calls();
    // Sends what has changed. Often: a few times a second.
    void States(Clock::time_point now);

    OnlineStatus Status(Clock::time_point now) const;

    // whether `server` is one to use: https, or this PC for tests
    static bool Usable(std::string_view server);

    // the server is out of reach for this long before the page is said to be
    static constexpr std::chrono::seconds kLost{30};

private:
    // what's open on the server
    struct Open {
        Config config;
        OnlineRoom room;
    };
    Answer Post(const Open& open, std::string_view what, std::string body, int timeout_ms = 15000,
                std::vector<std::string> more = {});
    std::chrono::milliseconds TryOpen(const Config& config, const OnlineRoom& room);
    // `force`: also what changed a moment ago. False when the server didn't take it.
    bool Send(Clock::time_point now, bool force);
    void Reached();
    void Failed(std::string why);
    void Drop(bool over);  // it's not open any more; `over`, nor about to be again

    Ports ports_;

    mutable std::mutex mutex_;  // what's below, never while the network is waited for
    std::optional<Open> open_;
    bool ready_ = false;  // it has the page's state, so phones see something
    int phones_ = 0;
    std::string url_;   // where phones last found it
    std::string problem_;
    std::optional<Clock::time_point> lost_since_;

    // Calls' own
    std::string answers_;  // JSON, for the next request
    int misses_ = 0;
    std::optional<std::pair<Open, Clock::time_point>> refused_;  // what the server said no to, and until when it's left

    bool woken_ = false;  // States' own: Calls has been told to look again

    std::mutex sending_;  // one state at a time, in order; what's below too
    std::string sent_key_, sent_songs_;
    uint64_t sent_revision_ = 0;
    int32_t sent_position_ = -1;
    bool sent_moving_ = false;
    Clock::time_point sent_at_{};  // the position
    Clock::time_point not_before_{};
};

}  // namespace band3::party_queue
