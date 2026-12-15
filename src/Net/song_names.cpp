#include "song_names.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <variant>
#include "liveless_rooms_client.h"
#include "liveless_rooms_socket.h"
#include "native_socket.h"

namespace band3::song_names {

namespace {

using namespace std::chrono_literals;
using namespace rooms::sockets;

// how long the thread waits on the socket at a time
constexpr auto kWake = 10ms;
// however a server answers, a report is over by then
constexpr auto kLongest = 15s;
// after the names go, how long to wait for the server to hang up on the
// half-closed connection, so they're read before the socket goes
constexpr auto kLinger = 2s;

}  // namespace

ReportSession::ReportSession(std::string version, std::vector<SongName> names)
    : version_(std::move(version)), names_(std::move(names)) {}

Bytes ReportSession::Connected(Clock::time_point now) {
    step_ = Step::kHello;
    hello_at_ = now;
    return rooms::Encode(rooms::ClientHello{.emulator = true, .language = "eng", .version = version_});
}

Bytes ReportSession::Received(const uint8_t* data, size_t size, Clock::time_point now) {
    Bytes out;
    reader_.Feed(data, size);
    while (!Over()) {
        const auto frame = reader_.Next();
        if (!frame) break;
        const auto message = rooms::DecodeServer(*frame);
        if (!message) continue;
        if (const auto* hello = std::get_if<rooms::ServerHello>(&*message)) {
            if (step_ != Step::kHello) continue;
            if (!hello->allowed) {
                outcome_ = Outcome::kNotTaken;
                error_ = "the server turns this band3 away";
                break;
            }
            step_ = Step::kInfo;
            info_by_ = now + kInfoWait;
        } else if (std::holds_alternative<rooms::Ping>(*message)) {
            const Bytes pong = rooms::Encode(rooms::Pong{});
            out.insert(out.end(), pong.begin(), pong.end());
        } else if (const auto* info = std::get_if<rooms::ServerInfo>(&*message)) {
            if (step_ != Step::kInfo) continue;
            if (!(info->features & rooms::kFeatureSongNames)) {
                outcome_ = Outcome::kNotTaken;
                error_ = "band3-rooms " + info->version + " doesn't take song names";
                break;
            }
            // every name at once: band3-rooms reads frames however they arrive
            for (const SongName& name : names_) {
                const Bytes frame_bytes = rooms::Encode(name);
                out.insert(out.end(), frame_bytes.begin(), frame_bytes.end());
            }
            outcome_ = Outcome::kSent;
        }
    }
    if (!Over() && reader_.Broken()) {
        outcome_ = Outcome::kNotTaken;
        error_ = "it answered, but not as a Rooms server";
    }
    return out;
}

Bytes ReportSession::Tick(Clock::time_point now) {
    if (Over()) return {};
    if (step_ == Step::kHello && now - hello_at_ >= kAnswerWait) {
        outcome_ = Outcome::kFailed;
        error_ = "it took the connection, but never answered the hello";
    } else if (step_ == Step::kInfo && now >= info_by_) {
        // not band3-rooms, or one before 0.3.0
        outcome_ = Outcome::kNotTaken;
        error_ = "it's a Rooms server that doesn't take song names";
    }
    return {};
}

void ReportSession::Closed() {
    if (Over()) return;
    if (step_ == Step::kHello) {
        outcome_ = Outcome::kFailed;
        error_ = "it closed the connection without answering";
    } else {
        outcome_ = Outcome::kNotTaken;
        error_ = "it closed the connection after its hello";
    }
}

void ReportSession::Failed(std::string error) {
    outcome_ = Outcome::kFailed;
    error_ = std::move(error);
}

Result Report(const std::string& host, uint16_t port, const std::string& version, std::vector<SongName> names) {
    ReportSession session(version, std::move(names));
    const auto result = [&] { return Result{session.outcome(), session.error()}; };
    const std::string server = host + ":" + std::to_string(port);
    if (!StartWinsock()) {
        session.Failed("Winsock didn't start");
        return result();
    }
    const std::vector<uint32_t> found = net::ResolveIPv4(host);
    if (found.empty()) {
        session.Failed("no IPv4 address for " + host);
        return result();
    }
    const auto never = [] { return false; };
    std::string failure;
    const socket_t s = Connect(found.front(), port, server, ReportSession::kAnswerWait, kWake, never, failure);
    if (s == kNoSocket) {
        session.Failed(failure);
        return result();
    }
    const auto started = ReportSession::Clock::now();
    auto now = started;
    if (!SendAll(s, session.Connected(now))) session.Closed();
    uint8_t buffer[1024];
    while (!session.Over() && now - started < kLongest) {
        const Ready ready = Wait(s, false, kWake);
        now = ReportSession::Clock::now();
        if (ready == Ready::kError) {
            session.Closed();
        } else if (ready == Ready::kYes) {
            const int n = static_cast<int>(recv(s, reinterpret_cast<char*>(buffer), sizeof(buffer), 0));
            if (n > 0) {
                const Bytes out = session.Received(buffer, static_cast<size_t>(n), now);
                if (!out.empty() && !SendAll(s, out)) {
                    session.Failed("the connection broke while sending");
                }
            } else if (n == 0 || !InProgress(LastError())) {
                session.Closed();
            }
        }
        session.Tick(now);
    }
    if (!session.Over()) session.Failed("no answer in time");
    if (session.outcome() == Outcome::kSent) {
        // Half-close and wait for the server to hang up: closing with its
        // pings unread would reset the connection, and could lose the names.
#ifdef _WIN32
        shutdown(s, SD_SEND);
#else
        shutdown(s, SHUT_WR);
#endif
        const auto linger_until = ReportSession::Clock::now() + kLinger;
        while (ReportSession::Clock::now() < linger_until) {
            const Ready ready = Wait(s, false, kWake);
            if (ready == Ready::kError) break;
            if (ready == Ready::kYes) {
                const int n = static_cast<int>(recv(s, reinterpret_cast<char*>(buffer), sizeof(buffer), 0));
                if (n == 0 || (n < 0 && !InProgress(LastError()))) break;
            }
        }
    }
    CloseSocket(s);
    return result();
}

void Queue::Add(SongName name, Clock::time_point now) {
    if (not_taken_ || name.song_id == 0 || name.title.empty() || name.artist.empty()) return;
    if (sent_.count(name.song_id)) return;
    for (const SongName& sending : sending_) {
        if (sending.song_id == name.song_id) return;
    }
    for (SongName& waiting : waiting_) {
        if (waiting.song_id == name.song_id) {
            waiting = std::move(name);
            return;
        }
    }
    waiting_.push_back(std::move(name));
    if (!due_) due_ = now + kBatchDelay;
}

std::optional<std::vector<SongName>> Queue::TakeDue(Clock::time_point now) {
    if (not_taken_ || !sending_.empty() || waiting_.empty() || !due_ || now < *due_) return std::nullopt;
    const size_t count = std::min(waiting_.size(), kMaxBatch);
    sending_.assign(std::make_move_iterator(waiting_.begin()), std::make_move_iterator(waiting_.begin() + count));
    waiting_.erase(waiting_.begin(), waiting_.begin() + count);
    due_.reset();
    return sending_;
}

void Queue::Finish(Outcome outcome, Clock::time_point now) {
    switch (outcome) {
    case Outcome::kSent:
        for (const SongName& name : sending_) sent_.insert(name.song_id);
        tries_ = 0;
        break;
    case Outcome::kNotTaken:
        not_taken_ = true;
        waiting_.clear();
        break;
    case Outcome::kFailed:
    case Outcome::kPending:
        if (++tries_ < kTries) {
            // back at the front, to go again later
            waiting_.insert(waiting_.begin(), std::make_move_iterator(sending_.begin()),
                            std::make_move_iterator(sending_.end()));
            sending_.clear();
            due_ = now + kRetryDelay;
            return;
        }
        // given up on: these names aren't sent this run
        tries_ = 0;
        break;
    }
    sending_.clear();
    if (!waiting_.empty() && !not_taken_) due_ = now + kBatchDelay;
}

std::optional<Queue::Clock::time_point> Queue::NextDue() const {
    if (not_taken_ || !sending_.empty() || waiting_.empty()) return std::nullopt;
    return due_;
}

namespace {

// The thread's state. Never destroyed: the thread is detached and may outlive main.
struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    Queue queue;
    bool started = false;
    std::string host, version;
    uint16_t port = 0;
    std::function<void(const std::string&)> log;
};

Shared& Get() {
    static Shared* shared = new Shared;
    return *shared;
}

void Run() {
    Shared& shared = Get();
    std::unique_lock lock(shared.mutex);
    for (;;) {
        const auto now = Queue::Clock::now();
        std::optional<std::vector<SongName>> batch = shared.queue.TakeDue(now);
        if (!batch) {
            if (const auto due = shared.queue.NextDue()) {
                shared.wake.wait_until(lock, *due);
            } else {
                shared.wake.wait(lock);
            }
            continue;
        }
        const std::string host = shared.host, version = shared.version;
        const uint16_t port = shared.port;
        const auto log = shared.log;
        lock.unlock();
        const size_t count = batch->size();
        const Result result = Report(host, port, version, std::move(*batch));
        switch (result.outcome) {
        case Outcome::kSent:
            log("song names: sent " + std::to_string(count) + " to " + host);
            break;
        case Outcome::kNotTaken:
            log("song names: " + host + " doesn't take them (" + result.error + "); none will be sent this run");
            break;
        default:
            log("song names: couldn't send " + std::to_string(count) + " to " + host + ": " + result.error);
            break;
        }
        lock.lock();
        shared.queue.Finish(result.outcome, Queue::Clock::now());
    }
}

}  // namespace

void Start(std::string host, uint16_t port, std::string version, std::function<void(const std::string&)> log) {
    Shared& shared = Get();
    {
        std::lock_guard lock(shared.mutex);
        if (shared.started) return;
        shared.started = true;
        shared.host = std::move(host);
        shared.port = port;
        shared.version = std::move(version);
        shared.log = log ? std::move(log) : [](const std::string&) {};
    }
    std::thread(Run).detach();
}

void Add(SongName name) {
    Shared& shared = Get();
    {
        std::lock_guard lock(shared.mutex);
        if (!shared.started) return;
        shared.queue.Add(std::move(name), Queue::Clock::now());
    }
    shared.wake.notify_one();
}

bool Started() {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    return shared.started;
}

}  // namespace band3::song_names
