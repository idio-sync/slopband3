#include "liveless_rooms_check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>
#include <variant>
#include "liveless_rooms_client.h"
#include "liveless_rooms_socket.h"
#include "native_socket.h"
#include "online.h"

namespace band3::rooms {

namespace {

using namespace std::chrono_literals;
using namespace sockets;

// how long the thread waits on the socket at a time: short, since an echo's
// due time is only looked at between waits (a reply wakes it at once)
constexpr auto kWake = 10ms;
// however a server answers, the check is over by then
constexpr auto kLongest = 15s;

double Ms(CheckSession::Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

// a ping as players read one: whole milliseconds, under one said so
std::string MsText(double ms) {
    if (ms < 1) return "<1 ms";
    return std::to_string(static_cast<long long>(std::lround(ms))) + " ms";
}

// "v0.3.0" as it came; a bare "0.3.0" (the Docker image's) gets its v
std::string VersionText(const std::string& version) {
    if (!version.empty() && version.front() >= '0' && version.front() <= '9') return "v" + version;
    return version;
}

}  // namespace

CheckSession::CheckSession(std::string server, std::string version) : version_(std::move(version)) {
    result_.state = ServerCheck::State::kChecking;
    result_.server = std::move(server);
}

Bytes CheckSession::Connected(Clock::duration took, Clock::time_point now) {
    // the connect is a round trip of its own: SYN, then SYN-ACK
    Time(took);
    step_ = Step::kHello;
    at_ = now;
    return Encode(ClientHello{.emulator = true, .language = "eng", .version = version_});
}

Bytes CheckSession::Received(const uint8_t* data, size_t size, Clock::time_point now) {
    Bytes out;
    reader_.Feed(data, size);
    while (!Over()) {
        const auto frame = reader_.Next();
        if (!frame) break;
        Handle(*frame, now, out);
    }
    if (!Over() && reader_.Broken()) {
        result_.state = ServerCheck::State::kFailed;
        result_.error = result_.server + " answered, but not as a Rooms server";
    }
    return out;
}

void CheckSession::Handle(const Frame& frame, Clock::time_point now, Bytes& out) {
    const auto message = DecodeServer(frame);
    if (!message) return;  // too short to read: nothing to time
    if (const auto* hello = std::get_if<ServerHello>(&*message)) {
        if (step_ != Step::kHello) return;
        Time(now - at_);
        if (!hello->allowed) {
            result_.state = ServerCheck::State::kFailed;
            result_.error = result_.server + " answered, but turns this band3 away (its operator allows only "
                                             "some versions)";
            return;
        }
        step_ = Step::kInfo;
        info_by_ = now + kInfoWait;
    } else if (std::holds_alternative<Ping>(*message)) {
        out = Encode(Pong{});
    } else if (const auto* info = std::get_if<ServerInfo>(&*message)) {
        if (step_ != Step::kInfo) return;
        result_.told_version = true;
        result_.version = info->version;
        result_.features = info->features;
        if (!(info->features & kFeatureEcho)) {
            Finish();
            return;
        }
        step_ = Step::kEchoGap;
        at_ = now + kEchoGap;
    } else if (const auto* reply = std::get_if<EchoReply>(&*message)) {
        if (step_ != Step::kEcho || reply->sequence != sequence_) return;
        Time(now - at_);
        if (++echoes_ >= kEchoes) {
            Finish();
            return;
        }
        step_ = Step::kEchoGap;
        at_ = now + kEchoGap;
    }
}

Bytes CheckSession::Tick(Clock::time_point now) {
    if (Over()) return {};
    switch (step_) {
    case Step::kHello:
        if (now - at_ >= kAnswerWait) {
            result_.state = ServerCheck::State::kFailed;
            result_.error = result_.server + " took the connection, but never answered band3's hello";
        }
        break;
    case Step::kInfo:
        // not band3-rooms, or one before 0.3.0: the connect and the hello are its ping
        if (now >= info_by_) Finish();
        break;
    case Step::kEchoGap:
        if (now >= at_) {
            step_ = Step::kEcho;
            at_ = now;
            return Encode(EchoRequest{++sequence_});
        }
        break;
    case Step::kEcho:
        if (now - at_ >= kEchoWait) Finish();
        break;
    }
    return {};
}

void CheckSession::Closed() {
    if (Over()) return;
    if (step_ == Step::kHello) {
        result_.state = ServerCheck::State::kFailed;
        result_.error = result_.server + " closed the connection without answering";
        return;
    }
    Finish();
}

void CheckSession::Failed(std::string error) {
    result_.state = ServerCheck::State::kFailed;
    result_.error = std::move(error);
}

void CheckSession::Time(Clock::duration round_trip) { round_trips_ms_.push_back(std::max(0.0, Ms(round_trip))); }

void CheckSession::Finish() {
    result_.state = ServerCheck::State::kReachable;
    std::vector<double> sorted = round_trips_ms_;
    std::sort(sorted.begin(), sorted.end());
    result_.round_trips = static_cast<int>(sorted.size());
    if (sorted.empty()) return;
    const size_t mid = sorted.size() / 2;
    result_.ping_ms = sorted.size() % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
    result_.ping_min_ms = sorted.front();
    result_.ping_max_ms = sorted.back();
}

ServerCheck RunServerCheck(const std::string& server, const std::string& version,
                           const std::function<bool()>& stopped) {
    CheckSession session(server, version);
    auto fail = [&](std::string error) {
        session.Failed(std::move(error));
        return session.result();
    };
    if (server.empty()) return fail("Type the Rooms server's address in first");
    const auto endpoint = online::ParseEndpoint(server, kPort);
    if (!endpoint) return fail("'" + server + "' isn't an address (host or host:port)");
    if (!StartWinsock()) return fail("Winsock didn't start");
    const std::vector<uint32_t> found = net::ResolveIPv4(endpoint->host);
    if (found.empty()) return fail("No IPv4 address for " + endpoint->host + ": check the name");
    const std::string address = Ipv4Text(found.front()) + ":" + std::to_string(endpoint->port);

    const auto started = CheckSession::Clock::now();
    std::string failure;
    const socket_t s = Connect(found.front(), endpoint->port, server, CheckSession::kAnswerWait, kWake, stopped, failure);
    if (s == kNoSocket) {
        ServerCheck result = fail(failure.empty() ? "Stopped" : failure);
        result.address = address;
        return result;
    }
    auto now = CheckSession::Clock::now();
    if (!SendAll(s, session.Connected(now - started, now))) session.Closed();
    uint8_t buffer[1024];
    while (!session.Over() && !stopped() && now - started < kLongest) {
        const Ready ready = Wait(s, false, kWake);
        now = CheckSession::Clock::now();
        if (ready == Ready::kError) {
            session.Closed();
        } else if (ready == Ready::kYes) {
            const int n = static_cast<int>(recv(s, reinterpret_cast<char*>(buffer), sizeof(buffer), 0));
            if (n > 0) {
                if (!SendAll(s, session.Received(buffer, static_cast<size_t>(n), now))) session.Closed();
            } else if (n == 0 || !InProgress(LastError())) {
                session.Closed();
            }
        }
        const Bytes out = session.Tick(now);
        if (!out.empty() && !session.Over() && !SendAll(s, out)) session.Closed();
    }
    CloseSocket(s);
    // stopped, or out of time: what it had
    if (!session.Over()) session.Closed();
    ServerCheck result = session.result();
    result.address = address;
    return result;
}

namespace {

// Each check is numbered: a thread whose number isn't the latest was replaced,
// and leaves the state be. The threads are detached, so the state is never
// destroyed (a thread may outlive main).
struct Shared {
    std::mutex mutex;
    uint64_t number = 0;
    ServerCheck check;
};

Shared& Get() {
    static Shared* shared = new Shared;
    return *shared;
}

}  // namespace

void StartServerCheck(std::string server, std::string version) {
    Shared& shared = Get();
    uint64_t number;
    {
        std::lock_guard lock(shared.mutex);
        number = ++shared.number;
        shared.check = {.state = ServerCheck::State::kChecking, .server = server};
    }
    std::thread([number, server = std::move(server), version = std::move(version)] {
        Shared& shared = Get();
        const auto replaced = [&] {
            std::lock_guard lock(shared.mutex);
            return shared.number != number;
        };
        ServerCheck result = RunServerCheck(server, version, replaced);
        std::lock_guard lock(shared.mutex);
        if (shared.number == number) shared.check = std::move(result);
    }).detach();
}

ServerCheck CurrentServerCheck() {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    return shared.check;
}

std::string ServerCheckValue(const ServerCheck& check) {
    switch (check.state) {
    case ServerCheck::State::kIdle: return "Test";
    case ServerCheck::State::kChecking: return "Testing...";
    case ServerCheck::State::kFailed: return "No connection";
    case ServerCheck::State::kReachable: break;
    }
    std::string value = MsText(check.ping_ms);
    if (!check.version.empty()) value += ", " + VersionText(check.version);
    return value;
}

std::string ServerCheckDetail(const ServerCheck& check) {
    switch (check.state) {
    case ServerCheck::State::kIdle: return {};
    case ServerCheck::State::kChecking: return "Connecting to " + check.server + "...";
    case ServerCheck::State::kFailed: return check.error;
    case ServerCheck::State::kReachable: break;
    }
    std::string text = check.server;
    if (!check.address.empty() && check.address.rfind(check.server, 0) != 0) text += " (" + check.address + ")";
    if (check.told_version) {
        text += " is band3-rooms " + (check.version.empty() ? std::string("(no version given)")
                                                             : VersionText(check.version)) + ".";
    } else {
        text += " answered as a Rooms server, without saying its version: band3-rooms before 0.3.0, or "
                "another Rooms server.";
    }
    text += " Ping " + MsText(check.ping_ms);
    if (check.round_trips > 1) {
        text += " (" + MsText(check.ping_min_ms) + " to " + MsText(check.ping_max_ms) + " over " +
                std::to_string(check.round_trips) + " round trips)";
    }
    text += ".";
    return text;
}

}  // namespace band3::rooms
