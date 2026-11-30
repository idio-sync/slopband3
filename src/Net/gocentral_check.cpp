#include "gocentral_check.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <random>
#include <thread>
#include <utility>
#include "liveless_rooms_client.h"
#include "liveless_rooms_socket.h"
#include "native_socket.h"
#include "online.h"

namespace band3::gocentral {

namespace {

using namespace std::chrono_literals;
using namespace rooms::sockets;
using Clock = std::chrono::steady_clock;

// Quazal's ports, as the game's packets name them: the stream type (3,
// RVSecure) and the port, the server's 1 and the game's 15
constexpr uint8_t kServerPort = 0x31;
constexpr uint8_t kGamePort = 0x3F;
constexpr uint8_t kTypeSyn = 0;
constexpr uint8_t kFlagAck = 0x1;
constexpr uint8_t kFlagNeedsAck = 0x4;

// how many SYNs, each waited on this long; the ping is their answers' median
constexpr int kTries = 3;
constexpr auto kAnswerWait = 2s;
constexpr auto kWake = 10ms;

int Sum(const uint8_t* data, size_t size) {
    int total = 0;
    for (size_t i = 0; i < size; ++i) total += data[i];
    return total;
}

std::string MsText(double ms) {
    if (ms < 1) return "<1 ms";
    return std::to_string(static_cast<long long>(std::lround(ms))) + " ms";
}

// a UDP answer to a connected socket that couldn't be delivered (nothing on
// the port): Windows says so as a reset, others as refused
bool PortClosed(int error) {
#ifdef _WIN32
    return error == WSAECONNRESET || error == WSAECONNREFUSED;
#else
    return error == ECONNREFUSED;
#endif
}

}  // namespace

uint8_t Checksum(const uint8_t* data, size_t size, const std::string& access_key) {
    // nex-go's v0 checksum: the key's bytes, the bytes past the last whole
    // word, and the bytes of the words' sum
    uint32_t words = 0;
    const size_t whole = size & ~size_t(3);
    for (size_t i = 0; i < whole; i += 4) {
        words += uint32_t(data[i]) | uint32_t(data[i + 1]) << 8 | uint32_t(data[i + 2]) << 16 |
                 uint32_t(data[i + 3]) << 24;
    }
    const uint8_t word_bytes[4] = {uint8_t(words), uint8_t(words >> 8), uint8_t(words >> 16), uint8_t(words >> 24)};
    const int total = Sum(reinterpret_cast<const uint8_t*>(access_key.data()), access_key.size()) +
                      Sum(data + whole, size - whole) + Sum(word_bytes, 4);
    return uint8_t(total & 0xFF);
}

Bytes SynPacket(uint32_t signature, const std::string& access_key) {
    Bytes packet = {
        kGamePort, kServerPort, uint8_t(kTypeSyn | kFlagNeedsAck << 3),
        0,           // session
        0, 0, 0, 0,  // packet signature: none before the connection
        0, 0,        // sequence
        uint8_t(signature), uint8_t(signature >> 8), uint8_t(signature >> 16), uint8_t(signature >> 24),
    };
    packet.push_back(Checksum(packet.data(), packet.size(), access_key));
    return packet;
}

Answer ReadAnswer(const uint8_t* data, size_t size, const std::string& access_key) {
    // source, destination, type and flags, session, then the checksum at least
    if (size < 5) return Answer::kNone;
    if (data[0] != kServerPort || data[1] != kGamePort) return Answer::kNone;
    const uint8_t type = data[2] & 7;
    const uint8_t flags = data[2] >> 3;
    if (type != kTypeSyn || !(flags & kFlagAck)) return Answer::kNone;
    return Checksum(data, size - 1, access_key) == data[size - 1] ? Answer::kAcknowledged : Answer::kOtherKey;
}

ServerCheck RunServerCheck(const std::string& server, uint16_t port, const std::function<bool()>& stopped) {
    ServerCheck result{.state = ServerCheck::State::kChecking, .server = server};
    auto fail = [&](std::string error) {
        result.state = ServerCheck::State::kFailed;
        result.error = std::move(error);
        return result;
    };
    if (server.empty()) return fail("Type the GoCentral server's address in first");
    const auto endpoint = online::ParseEndpoint(server, port);
    if (!endpoint) return fail("'" + server + "' isn't a server's name or address");
    if (endpoint->port != port) {
        return fail("The game always uses port " + std::to_string(port) + ": type the server's name alone");
    }
    if (!StartWinsock()) return fail("Winsock didn't start");
    const std::vector<uint32_t> found = net::ResolveIPv4(endpoint->host);
    if (found.empty()) return fail("No IPv4 address for " + endpoint->host + ": check the name");
    result.address = rooms::Ipv4Text(found.front()) + ":" + std::to_string(port);

    const socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return fail("Couldn't make a socket");
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = found.front();
    // connected, so only the server's datagrams come in, and a closed port says so
    if (!SetNonBlocking(s) || connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0) {
        CloseSocket(s);
        return fail("Couldn't make a socket");
    }

    std::mt19937 random(std::random_device{}());
    std::vector<double> round_trips;
    bool other_key = false;
    bool closed = false;
    for (int attempt = 0; attempt < kTries && !closed && !stopped(); ++attempt) {
        const uint32_t signature = random();
        const Bytes syn = SynPacket(signature);
        const auto sent = Clock::now();
        if (send(s, reinterpret_cast<const char*>(syn.data()), static_cast<int>(syn.size()), kSendFlags) < 0) {
            closed = PortClosed(LastError());
            break;
        }
        while (!stopped() && Clock::now() - sent < kAnswerWait) {
            if (Wait(s, false, kWake) != Ready::kYes) continue;
            uint8_t buffer[1500];
            const int n = static_cast<int>(recv(s, reinterpret_cast<char*>(buffer), sizeof(buffer), 0));
            if (n < 0) {
                if (InProgress(LastError())) continue;
                closed = PortClosed(LastError());
                break;
            }
            const Answer answer = ReadAnswer(buffer, static_cast<size_t>(n));
            if (answer == Answer::kNone) continue;  // something else of the server's
            if (answer == Answer::kOtherKey) other_key = true;
            round_trips.push_back(std::chrono::duration<double, std::milli>(Clock::now() - sent).count());
            break;
        }
    }
    CloseSocket(s);

    if (round_trips.empty()) {
        if (stopped()) return fail("Stopped");
        if (closed) {
            return fail(result.address + " is up, but nothing answers on port " + std::to_string(port) +
                        ": GoCentral isn't running there");
        }
        return fail("No answer from " + server + " (" + result.address + "): GoCentral isn't running there, or "
                    "a firewall drops UDP port " + std::to_string(port));
    }
    if (other_key) {
        return fail(server + " is a GoCentral server, but not one for Rock Band 3 on the Xbox 360, which band3 "
                    "plays as: its operator set it up for another console");
    }
    std::sort(round_trips.begin(), round_trips.end());
    const size_t mid = round_trips.size() / 2;
    result.ping_ms = round_trips.size() % 2 ? round_trips[mid] : (round_trips[mid - 1] + round_trips[mid]) / 2;
    result.round_trips = static_cast<int>(round_trips.size());
    result.state = ServerCheck::State::kReachable;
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

void StartServerCheck(std::string server) {
    Shared& shared = Get();
    uint64_t number;
    {
        std::lock_guard lock(shared.mutex);
        number = ++shared.number;
        shared.check = {.state = ServerCheck::State::kChecking, .server = server};
    }
    std::thread([number, server = std::move(server)] {
        Shared& shared = Get();
        const auto replaced = [&] {
            std::lock_guard lock(shared.mutex);
            return shared.number != number;
        };
        ServerCheck result = RunServerCheck(server, kAuthPort, replaced);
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
    return MsText(check.ping_ms);
}

std::string ServerCheckDetail(const ServerCheck& check) {
    switch (check.state) {
    case ServerCheck::State::kIdle: return {};
    case ServerCheck::State::kChecking: return "Asking " + check.server + " for a connection...";
    case ServerCheck::State::kFailed: return check.error;
    case ServerCheck::State::kReachable: break;
    }
    std::string text = check.server;
    if (!check.address.empty() && check.address.rfind(check.server, 0) != 0) text += " (" + check.address + ")";
    text += " answered as a GoCentral server for Rock Band 3. Ping " + MsText(check.ping_ms) +
            ". The test doesn't log in: when you play, Rock Central signs in with player 1's profile name.";
    return text;
}

}  // namespace band3::gocentral
