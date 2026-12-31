#include "party_relay.h"
#include <algorithm>
#include <cstdlib>
#include <utility>
#include "src/Net/http_request.h"
#include "src/Net/json.h"

namespace band3::party_queue {

using http::JsonString;
using std::chrono::milliseconds;

namespace {

// at most this often, unless a guest is waiting to see what they did
constexpr milliseconds kSendGap{1000};
constexpr milliseconds kSendRetry{5000};
// between looks at whether there's anything to open
constexpr milliseconds kIdle{500};
constexpr std::chrono::seconds kRefused{60};
// the pages move the song on themselves: only when they'd be this far out
constexpr int64_t kDriftMs = 3000;
// The server answers a request that waits for calls within this, and band3
// finds out that much sooner that it can't reach it
constexpr int kWaitS = 20;

std::string ServerError(const Relay::Answer& a) {
    if (a.status == 0) return "Can't reach the server";
    if (const auto v = json::Parse(a.body); v && !(*v)["error"].Text().empty()) return (*v)["error"].Text();
    // from the proxy in front of it
    if (a.status >= 502 && a.status <= 504) return "Can't reach the server";
    return "The server answered with an error (" + std::to_string(a.status) + ")";
}

}  // namespace

bool Relay::Usable(std::string_view server) {
    if (server.starts_with("https://")) return server.size() > 8;
    for (const std::string_view local : {"http://127.0.0.1:", "http://localhost:"}) {
        if (server.starts_with(local)) return true;
    }
    return false;
}

void Relay::Reached() {
    std::lock_guard lock(mutex_);
    problem_.clear();
    if (!ready_) return;
    lost_since_.reset();
    url_ = open_->config.server + "/" + open_->room.code;
}

void Relay::Failed(std::string why) {
    std::lock_guard lock(mutex_);
    if (!lost_since_) lost_since_ = Clock::now();
    problem_ = std::move(why);
}

void Relay::Drop(bool over) {
    std::lock_guard lock(mutex_);
    open_.reset();
    ready_ = false;
    phones_ = 0;
    if (over) url_.clear();
    if (!lost_since_) lost_since_ = Clock::now();
}

OnlineStatus Relay::Status(Clock::time_point now) const {
    const Config config = ports_.config();
    std::lock_guard lock(mutex_);
    OnlineStatus out;
    out.on = config.on;
    if (!config.on) return out;
    out.problem = problem_;
    out.url = url_;
    out.connected = !url_.empty() && (!lost_since_ || now - *lost_since_ < kLost);
    out.phones = phones_;
    if (out.connected) out.problem.clear();
    return out;
}

Relay::Answer Relay::Post(const Open& open, std::string_view what, std::string body, int timeout_ms,
                          std::vector<std::string> more) {
    Request r;
    r.path = "/api/host/" + std::string(what);
    r.body = std::move(body);
    r.timeout_ms = timeout_ms;
    r.headers = std::move(more);
    r.headers.push_back("Content-Type: application/json");
    r.headers.push_back("Authorization: Bearer " + open.room.secret);
    r.headers.push_back("X-Party: " + open.room.code);
    return ports_.send(open.config.server + r.path, r);
}

milliseconds Relay::TryOpen(const Config& config, const OnlineRoom& room) {
    std::optional<Open> was;
    {
        std::lock_guard lock(mutex_);
        was = open_;
    }
    // another party, or another server: the one there is over
    const bool same = was && was->config.server == config.server && was->room.secret == room.secret;
    if (was && !same) {
        Post(*was, "close", "{}", 5000);
        Drop(true);
    }
    const Open wanted{config, room};
    const Answer a = Post(wanted, "open",
                          "{\"v\":1,\"code\":" + JsonString(room.code) + ",\"replaces\":" +
                              JsonString(same ? was->room.code : "") + ",\"key\":" + JsonString(config.key) + "}");
    if (a.status != 200) {
        Failed(ServerError(a));
        // 5 s, then 10, 20 and 40; a server that says no is asked now and
        // then, and at once when it's asked for something else
        misses_ = std::min(misses_ + 1, 4);
        if (a.status == 0 || a.status >= 500) return milliseconds(2500 << misses_);
        refused_ = {wanted, Clock::now() + kRefused};
        return kIdle;
    }
    misses_ = 0;
    answers_.clear();
    const auto reply = json::Parse(a.body);
    {
        std::lock_guard lock(sending_);
        // what it kept from before is as good as new, but not known to be
        sent_key_.clear();
        sent_revision_ = 0;
        sent_songs_ = reply ? (*reply)["songs"].Text() : std::string();
        std::lock_guard mine(mutex_);
        open_ = wanted;
        // with a new code it still has what the pages show
        ready_ = reply && (*reply)["state"].Bool();
    }
    Reached();
    Send(Clock::now(), true);
    return milliseconds(0);
}

milliseconds Relay::Calls() {
    const Config config = ports_.config();
    std::optional<Open> open;
    {
        std::lock_guard lock(mutex_);
        open = open_;
    }
    if (!config.on || !Usable(config.server)) {
        if (open) {
            Post(*open, "close", "{}", 5000);
        }
        {
            std::lock_guard lock(mutex_);
            url_.clear();
        }
        if (open) {
            Drop(true);
        }
        misses_ = 0;
        std::lock_guard lock(mutex_);
        lost_since_.reset();
        problem_ = config.on ? "party_online_server isn't an https address" : std::string();
        refused_.reset();
        return kIdle;
    }
    const OnlineRoom room = ports_.state().room;
    if (refused_ && refused_->first.config == config && refused_->first.room == room && Clock::now() < refused_->second) {
        return kIdle;
    }
    refused_.reset();
    if (!open || !(open->config == config) || !(open->room == room)) return TryOpen(config, room);

    const Answer a = Post(*open, "next", "{\"wait_s\":" + std::to_string(kWaitS) + ",\"answers\":[" + answers_ + "]}",
                          (kWaitS + 10) * 1000);
    if (a.status == 404) {
        // the server has started anew
        Drop(false);
        return milliseconds(0);
    }
    const auto reply = a.status == 200 ? json::Parse(a.body) : std::nullopt;
    if (!reply) {
        Failed(ServerError(a));
        misses_ = std::min(misses_ + 1, 4);
        return milliseconds(500 << misses_);
    }
    misses_ = 0;
    answers_.clear();
    Reached();
    {
        std::lock_guard lock(mutex_);
        phones_ = static_cast<int>((*reply)["phones"].Number(0));
    }
    const auto& calls = (*reply)["calls"].Items();
    for (const json::Value& c : calls) {
        const std::string said = ports_.call(c["body"].Text(), c["device"].Text());
        answers_ += (answers_.empty() ? "" : ",") + ("{\"id\":" + c["id"].Text() + ",\"reply\":" + said + "}");
    }
    // the page they're on shows what they did when it hears that it was done
    if (!calls.empty()) Send(Clock::now(), true);
    return milliseconds(0);
}

void Relay::States(Clock::time_point now) {
    std::optional<Open> open;
    {
        std::lock_guard lock(mutex_);
        open = open_;
    }
    if (!open) return;
    // Calls has another party to open, or none, and may be waiting for this one's
    const Config config = ports_.config();
    if (!(open->config == config) || !(open->room == ports_.state().room)) {
        if (!std::exchange(woken_, true)) Post(*open, "wake", "{}", 5000);
        return;
    }
    woken_ = false;
    Send(now, false);
}

bool Relay::Send(Clock::time_point now, bool force) {
    std::lock_guard sending(sending_);
    if (!force && now < not_before_) return true;
    not_before_ = now + kSendGap;
    std::optional<Open> open;
    {
        std::lock_guard lock(mutex_);
        open = open_;
    }
    if (!open) return false;
    const OnlineState state = ports_.state();
    if (!(state.room == open->room)) return false;  // Calls opens that one first

    if (!state.songs.empty() && state.songs != sent_songs_) {
        const auto songs = ports_.songs();
        if (!songs) return false;
        const Answer a = Post(*open, "songs", *songs, 60000, {"X-Songs: " + state.songs});
        if (a.status != 200) {
            not_before_ = now + kSendRetry;
            Failed(ServerError(a));
            return false;
        }
        sent_songs_ = state.songs;
    }

    const int64_t gone = std::chrono::duration_cast<milliseconds>(now - sent_at_).count();
    const int64_t expected = sent_position_ + (sent_moving_ ? gone : 0);
    const bool drifted = state.position_ms >= 0 && std::abs(expected - state.position_ms) > kDriftMs;
    const bool news = state.key != sent_key_ || drifted;
    const bool guests = state.revision != sent_revision_;
    if (!news && !guests) return true;

    std::string body = "{";
    if (news) body += "\"shared\":" + state.shared;
    if (guests) {
        body += std::string(news ? "," : "") + "\"guests\":{";
        bool first = true;
        for (const auto& [token, mine] : ports_.guests()) {
            body += (first ? "" : ",") + JsonString(token) + ":" + mine;
            first = false;
        }
        body += "}";
    }
    const Answer a = Post(*open, "state", body + "}");
    if (a.status != 200) {
        not_before_ = now + kSendRetry;
        sent_key_.clear();
        sent_revision_ = 0;
        Failed(ServerError(a));
        return false;
    }
    if (news) {
        sent_key_ = state.key;
        sent_position_ = state.position_ms;
        sent_moving_ = state.moving;
        sent_at_ = now;
    }
    if (guests) sent_revision_ = state.revision;
    const auto reply = json::Parse(a.body);
    {
        std::lock_guard lock(mutex_);
        ready_ = open_.has_value();
        if (reply && ready_) phones_ = static_cast<int>((*reply)["phones"].Number(phones_));
    }
    Reached();
    return true;
}

}  // namespace band3::party_queue
