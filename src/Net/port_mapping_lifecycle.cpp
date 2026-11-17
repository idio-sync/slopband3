#include "port_mapping_lifecycle.h"
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <utility>
#include "port_mapping_protocol.h"

namespace band3::port_mapping {

using Clock = Mapper::Clock;

struct Mapper::Shared {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;
    bool finished = false;
    Status status;
    // the game's online socket: open or not, and when it last opened and closed
    bool online = false;
    Clock::time_point online_since{};
    Clock::time_point offline_since{};
    // Status::external_ipv4 while it's a public address, for PublicAddress
    std::atomic<uint32_t> public_ipv4{0};
    // Stop gave up waiting: the process is on its way out, and the log may go
    // before the thread does
    std::atomic<bool> abandoned{false};
    Timing timing;
};

namespace {

std::string Ipv4Text(uint32_t address) {
    uint8_t b[4];
    std::memcpy(b, &address, 4);
    return std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." +
           std::to_string(b[3]);
}

// a permanent mapping's "renew": far enough off never to come, near enough
// that the clock's arithmetic doesn't overflow
constexpr auto kNever = std::chrono::hours(24 * 365);

// One run of the thread: the address at start, then mapped while the game is
// online, until Stop.
class Worker {
public:
    Worker(std::shared_ptr<Mapper::Shared> shared, std::unique_ptr<Router> router, Mapper::Log log)
        : shared_(std::move(shared)), router_(std::move(router)), log_(std::move(log)) {
        context_.stopping = [this] { return Stopping(); };
        context_.trying = [this](Method method) { Trying(method); };
        context_.log = [this](const std::string& line) { Log(line); };
        std::lock_guard<std::mutex> lock(shared_->mutex);
        port_ = "UDP " + std::to_string(shared_->status.port);
        timing_ = shared_->timing;
    }

    void Run() {
        LearnAddress();
        // the router holds the port (held), not yet asked or let go (idle),
        // or wouldn't map it while the game is online (failed)
        enum class Phase { kIdle, kHeld, kFailed } phase = Phase::kIdle;
        Router::Mapping mapping;
        Clock::time_point renew_at{};
        for (;;) {
            if (phase == Phase::kIdle) {
                if (!WaitOnline()) break;
                phase = Map(mapping, renew_at) ? Phase::kHeld : Phase::kFailed;
            } else if (phase == Phase::kFailed) {
                if (!WaitLeft()) break;
                Log("port mapping: the game left online; " + port_ + " stays closed");
                Publish(State::kWaiting, Method::kNone, 0, address_error_);
                phase = Phase::kIdle;
            } else {
                const Held held = WaitHeld(renew_at);
                if (held == Held::kStop) break;
                if (held == Held::kLeft) {
                    Log("port mapping: the game left online; deleting the mapping of " + port_);
                    Delete(mapping);
                    Publish(State::kRemoved, mapping.method, 0, {});
                    phase = Phase::kIdle;
                    continue;
                }
                std::string error;
                if (router_->Renew(context_, mapping, error)) {
                    NoteAddress(mapping.external_ipv4);
                    Publish(State::kMapped, mapping.method, mapping.lease_s, {});
                    Log("port mapping: " + port_ + " renewed by " + std::string(MethodLabel(mapping.method)) +
                        (mapping.lease_s ? " for " + std::to_string(mapping.lease_s) + " s" : std::string()));
                    renew_at = RenewAt(mapping);
                    continue;
                }
                // Stop cut the renewal short: the mapping's still to delete
                if (Stopping()) break;
                Log("port mapping: renewing " + port_ + " failed (" + error + "); asking again");
                phase = Map(mapping, renew_at) ? Phase::kHeld : Phase::kFailed;
            }
        }
        if (phase == Phase::kHeld) Delete(mapping);
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->status.state = State::kOff;
        shared_->status.lease_s = 0;
        shared_->finished = true;
        shared_->wake.notify_all();
    }

private:
    enum class Held { kStop, kLeft, kRenew };

    void Log(const std::string& line) {
        if (log_ && !shared_->abandoned) log_(false, line);
    }

    void Warn(const std::string& line) {
        if (log_ && !shared_->abandoned) log_(true, line);
    }

    bool Stopping() {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        return shared_->stop;
    }

    void Publish(State state, Method method, uint32_t lease_s, std::string error) {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        Status& status = shared_->status;
        status.state = state;
        status.method = method;
        status.external_ipv4 = external_;
        status.lease_s = lease_s;
        status.error = std::move(error);
    }

    // the router is being asked this way: looking while learning the
    // address, searching while mapping
    void Trying(Method method) {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->status.state = trying_;
        shared_->status.method = method;
    }

    // what the router says its public address is; a private one is kept for
    // the status, but not handed out
    void NoteAddress(uint32_t address) {
        if (!address) return;
        address_error_.clear();
        const bool changed = address != external_;
        external_ = address;
        if (IsPrivateAddress(address)) {
            if (changed) {
                Warn("port mapping: the router's public address " + Ipv4Text(address) +
                     " is a private one (is it behind another router?); not telling players it");
            }
            shared_->public_ipv4 = 0;
        } else {
            shared_->public_ipv4 = address;
        }
    }

    // At start: the address players are told, without opening the port.
    void LearnAddress() {
        trying_ = State::kLooking;
        Publish(State::kLooking, Method::kNone, 0, {});
        Method method = Method::kNone;
        std::string error;
        const uint32_t address = router_->LearnAddress(context_, method, error);
        if (Stopping()) return;
        if (address) {
            NoteAddress(address);
            Log("port mapping: the router's public address is " + Ipv4Text(address) + " (asked by " +
                std::string(MethodLabel(method)) + "); " + port_ + " stays closed until the game goes online");
        } else {
            address_error_ = error;
            Log("port mapping: the router didn't say its public address (" + error + "); " + port_ +
                " stays closed until the game goes online");
        }
        Publish(State::kWaiting, method, 0, address_error_);
    }

    bool Map(Router::Mapping& mapping, Clock::time_point& renew_at) {
        Log("port mapping: the game is online; asking the router to forward " + port_);
        trying_ = State::kSearching;
        Publish(State::kSearching, Method::kNone, 0, {});
        mapping = {};
        std::string error;
        if (!router_->Map(context_, mapping, error)) {
            if (Stopping()) return false;
            Publish(State::kFailed, mapping.method, 0, error);
            Log("port mapping: " + port_ + " not mapped: " + error);
            return false;
        }
        NoteAddress(mapping.external_ipv4);
        Publish(State::kMapped, mapping.method, mapping.lease_s, {});
        Log("port mapping: " + port_ + " mapped by " + std::string(MethodLabel(mapping.method)) +
            ", public address " + (external_ ? Ipv4Text(external_) : std::string("unknown")) +
            (mapping.lease_s ? ", for " + std::to_string(mapping.lease_s) + " s" : ", until band3 deletes it"));
        renew_at = RenewAt(mapping);
        return true;
    }

    Clock::time_point RenewAt(const Router::Mapping& mapping) const {
        // a permanent mapping (UPnP's lease 0) needs no renewing
        if (mapping.lease_s == 0) return Clock::now() + kNever;
        const auto half = std::chrono::milliseconds(mapping.lease_s * 500ull);
        return Clock::now() + std::max(half, timing_.min_renew);
    }

    void Delete(const Router::Mapping& mapping) {
        if (router_->Delete(context_, mapping)) {
            Log("port mapping: " + port_ + " unmapped (" + std::string(MethodLabel(mapping.method)) + ")");
        } else {
            Warn("port mapping: the router didn't confirm deleting " + port_ +
                 (mapping.lease_s ? "; it lapses within " + std::to_string(mapping.lease_s) + " s" : std::string()));
        }
    }

    // until the game goes online: false if Stop came first
    bool WaitOnline() {
        std::unique_lock<std::mutex> lock(shared_->mutex);
        shared_->wake.wait(lock, [&] { return shared_->stop || shared_->online; });
        return !shared_->stop;
    }

    // until the game has been offline for leave_grace: false if Stop came first
    bool WaitLeft() {
        std::unique_lock<std::mutex> lock(shared_->mutex);
        for (;;) {
            if (shared_->stop) return false;
            if (shared_->online) {
                shared_->wake.wait(lock);
                continue;
            }
            const auto left_at = shared_->offline_since + timing_.leave_grace;
            if (Clock::now() >= left_at) return true;
            shared_->wake.wait_until(lock, left_at);
        }
    }

    // while the port is mapped: until Stop, the game gone for leave_grace, or
    // the time to renew
    Held WaitHeld(Clock::time_point renew_at) {
        std::unique_lock<std::mutex> lock(shared_->mutex);
        for (;;) {
            if (shared_->stop) return Held::kStop;
            const auto now = Clock::now();
            auto until = renew_at;
            if (!shared_->online) {
                const auto left_at = shared_->offline_since + timing_.leave_grace;
                if (now >= left_at) return Held::kLeft;
                until = std::min(until, left_at);
            }
            if (now >= renew_at) return Held::kRenew;
            shared_->wake.wait_until(lock, until);
        }
    }

    std::shared_ptr<Mapper::Shared> shared_;
    std::unique_ptr<Router> router_;
    Mapper::Log log_;
    Router::Context context_;
    Timing timing_;
    std::string port_;  // "UDP 9103", for the log
    // the state Trying publishes
    State trying_ = State::kLooking;
    // the router's public address as it last said, network order
    uint32_t external_ = 0;
    // why the address isn't known, from the start, while it isn't
    std::string address_error_;
};

}  // namespace

Mapper::~Mapper() {
    if (!thread_.joinable()) return;
    shared_->abandoned = true;
    thread_.detach();
}

std::shared_ptr<Mapper::Shared> Mapper::Get() const {
    std::lock_guard<std::mutex> lock(control_);
    return shared_;
}

void Mapper::Start(uint16_t port, std::unique_ptr<Router> router, Log log, Timing timing) {
    std::lock_guard<std::mutex> lock(control_);
    if (shared_) return;
    auto shared = std::make_shared<Shared>();
    shared->timing = timing;
    shared->status.port = port;
    shared->status.state = State::kLooking;
    shared_ = shared;
    fast_ = shared.get();
    thread_ = std::thread([shared, router = std::move(router), log = std::move(log)]() mutable {
        Worker(std::move(shared), std::move(router), std::move(log)).Run();
    });
}

void Mapper::Skip(uint16_t port, std::string why) {
    std::lock_guard<std::mutex> lock(control_);
    if (shared_) return;
    auto shared = std::make_shared<Shared>();
    shared->status.port = port;
    shared->status.error = std::move(why);
    shared_ = shared;
    fast_ = shared.get();
}

bool Mapper::Stop() {
    std::thread thread;
    std::shared_ptr<Shared> shared;
    {
        std::lock_guard<std::mutex> lock(control_);
        thread = std::move(thread_);
        shared = shared_;
    }
    if (!thread.joinable()) return true;
    bool finished = false;
    {
        std::unique_lock<std::mutex> lock(shared->mutex);
        shared->stop = true;
        shared->wake.notify_all();
        finished = shared->wake.wait_for(lock, shared->timing.stop_wait, [&] { return shared->finished; });
    }
    if (finished) {
        thread.join();
    } else {
        shared->abandoned = true;
        thread.detach();
    }
    return finished;
}

void Mapper::SetGameOnline(bool online) {
    const auto shared = Get();
    if (!shared) return;
    std::lock_guard<std::mutex> lock(shared->mutex);
    if (shared->online == online) return;
    shared->online = online;
    (online ? shared->online_since : shared->offline_since) = Clock::now();
    shared->wake.notify_all();
}

Status Mapper::GetStatus() const {
    const auto shared = Get();
    if (!shared) return {};
    std::lock_guard<std::mutex> lock(shared->mutex);
    return shared->status;
}

uint32_t Mapper::PublicAddress() const {
    const Shared* shared = fast_;
    return shared ? shared->public_ipv4.load() : 0;
}

bool Mapper::Settled(Clock::time_point now) const {
    const auto shared = Get();
    if (!shared) return true;
    std::lock_guard<std::mutex> lock(shared->mutex);
    switch (shared->status.state) {
        case State::kOff:
        case State::kMapped:
        case State::kFailed: return true;
        default: break;
    }
    // offline, there's no mapping to wait for
    if (!shared->online) return true;
    return now - shared->online_since >= shared->timing.settle_cap;
}

}  // namespace band3::port_mapping
