// Checks Settings' Test connection for the Rooms server
// (src/Net/liveless_rooms_check.cpp): its session packet by packet, against
// tests/golden's vectors (band3-rooms' too), and a whole check over this
// machine's loopback against a scripted server.

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include "src/Net/liveless_rooms_check.h"
#include "src/Net/native_socket.h"
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace band3::rooms;
using namespace std::chrono_literals;

namespace {

using Clock = CheckSession::Clock;
using State = ServerCheck::State;

Bytes GoldenBytes(const std::string& name) {
    static const std::map<std::string, std::string> golden = [] {
        std::map<std::string, std::string> lines;
        std::ifstream file(std::filesystem::path(BAND3_GOLDEN_DIR) / "liveless_rooms_packets.txt");
        std::string line;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            std::istringstream fields(line);
            std::string key, hex;
            fields >> key >> hex;
            lines[key] = hex;
        }
        return lines;
    }();
    const auto it = golden.find(name);
    REQUIRE_MESSAGE(it != golden.end(), "no golden vector " << name);
    Bytes bytes;
    for (size_t i = 0; i + 1 < it->second.size(); i += 2) {
        bytes.push_back(static_cast<uint8_t>(std::stoi(it->second.substr(i, 2), nullptr, 16)));
    }
    return bytes;
}

// a check and its clock, which only moves when told
struct Harness {
    CheckSession session{"rooms.example", "band3-test"};
    Clock::time_point now{};

    Bytes Feed(const Bytes& bytes) { return session.Received(bytes.data(), bytes.size(), now); }
    Bytes Feed(const std::string& golden) { return Feed(GoldenBytes(golden)); }
    Bytes After(Clock::duration d) {
        now += d;
        return session.Tick(now);
    }
    // connected in 20 ms, and the hello answered 30 ms after it went
    void Hello() {
        CHECK(session.Connected(20ms, now) == GoldenBytes("client_hello"));
        now += 30ms;
        CHECK(Feed("server_hello").empty());
    }
};

}  // namespace

TEST_CASE("band3-rooms: its version from the info after the hello, and its ping from echoes") {
    Harness h;
    h.Hello();
    CHECK_FALSE(h.session.Over());
    CHECK(h.Feed("server_info").empty());
    // the first echo waits out the server's frame gap
    CHECK(h.After(CheckSession::kEchoGap - 1ms).empty());
    const std::vector<int> echoes_ms = {40, 50, 10, 60};
    for (size_t i = 0; i < echoes_ms.size(); i++) {
        const Bytes request = h.After(i == 0 ? 1ms : CheckSession::kEchoGap);
        CHECK(request == Encode(EchoRequest{static_cast<uint32_t>(i + 1)}));
        h.now += std::chrono::milliseconds(echoes_ms[i]);
        CHECK(h.Feed(Encode(EchoReply{static_cast<uint32_t>(i + 1)})).empty());
    }
    REQUIRE(h.session.Over());
    const ServerCheck& r = h.session.result();
    CHECK(r.state == State::kReachable);
    CHECK(r.told_version);
    CHECK(r.version == "0.3.0");
    CHECK(r.features == (kFeaturePortCheck | kFeatureEcho));
    // the connect, the hello and four echoes: 10 20 30 40 50 60
    CHECK(r.round_trips == 6);
    CHECK(r.ping_ms == doctest::Approx(35));
    CHECK(r.ping_min_ms == doctest::Approx(10));
    CHECK(r.ping_max_ms == doctest::Approx(60));
    CHECK(ServerCheckValue(r) == "35 ms, v0.3.0");
    CHECK(ServerCheckDetail(r) ==
          "rooms.example is band3-rooms v0.3.0. Ping 35 ms (10 ms to 60 ms over 6 round trips).");
}

TEST_CASE("a server that says nothing after its hello is timed by the connect and the hello, never echoed") {
    Harness h;
    h.Hello();
    CHECK(h.After(CheckSession::kInfoWait - 1ms).empty());
    CHECK_FALSE(h.session.Over());
    CHECK(h.After(1ms).empty());
    REQUIRE(h.session.Over());
    const ServerCheck& r = h.session.result();
    CHECK(r.state == State::kReachable);
    CHECK_FALSE(r.told_version);
    CHECK(r.round_trips == 2);
    CHECK(r.ping_ms == doctest::Approx(25));
    CHECK(ServerCheckValue(r) == "25 ms");
    CHECK(ServerCheckDetail(r).find("without saying its version") != std::string::npos);
}

TEST_CASE("a band3-rooms without echoes is timed by the connect and the hello") {
    Harness h;
    h.Hello();
    CHECK(h.Feed(Encode(ServerInfo{kFeaturePortCheck, "v0.2.9"})).empty());
    REQUIRE(h.session.Over());
    CHECK(h.session.result().state == State::kReachable);
    CHECK(h.session.result().version == "v0.2.9");
    CHECK(h.session.result().round_trips == 2);
}

TEST_CASE("an echo that doesn't come back ends the check with what it has") {
    Harness h;
    h.Hello();
    h.Feed("server_info");
    CHECK_FALSE(h.After(CheckSession::kEchoGap).empty());
    // another echo's answer isn't this one's
    h.now += 5ms;
    h.Feed(Encode(EchoReply{7}));
    CHECK_FALSE(h.session.Over());
    h.After(CheckSession::kEchoWait);
    REQUIRE(h.session.Over());
    CHECK(h.session.result().state == State::kReachable);
    CHECK(h.session.result().round_trips == 2);
}

TEST_CASE("a ping during the check is answered") {
    Harness h;
    h.Hello();
    CHECK(h.Feed("ping") == GoldenBytes("pong"));
    CHECK_FALSE(h.session.Over());
}

TEST_CASE("a server that turns band3 away fails the check") {
    Harness h;
    h.session.Connected(20ms, h.now);
    h.Feed(Encode(ServerHello{false, true, {}}));
    REQUIRE(h.session.Over());
    CHECK(h.session.result().state == State::kFailed);
    CHECK(h.session.result().error.find("turns this band3 away") != std::string::npos);
    CHECK(ServerCheckValue(h.session.result()) == "No connection");
}

TEST_CASE("no answer to the hello, a hang-up before it, or a stream that isn't Rooms fail the check") {
    {
        Harness h;
        h.session.Connected(20ms, h.now);
        h.After(CheckSession::kAnswerWait - 1ms);
        CHECK_FALSE(h.session.Over());
        h.After(1ms);
        CHECK(h.session.result().state == State::kFailed);
        CHECK(h.session.result().error.find("never answered") != std::string::npos);
    }
    {
        Harness h;
        h.session.Connected(20ms, h.now);
        h.session.Closed();
        CHECK(h.session.result().state == State::kFailed);
        CHECK(h.session.result().error == "rooms.example closed the connection without answering");
    }
    {
        Harness h;
        h.session.Connected(20ms, h.now);
        const std::string http = "HTTP/1.1 400 Bad Request\r\n\r\n";
        h.session.Received(reinterpret_cast<const uint8_t*>(http.data()), http.size(), h.now);
        CHECK(h.session.result().state == State::kFailed);
        CHECK(h.session.result().error == "rooms.example answered, but not as a Rooms server");
    }
}

TEST_CASE("a hang-up after the hello still says what was timed") {
    Harness h;
    h.Hello();
    h.session.Closed();
    CHECK(h.session.result().state == State::kReachable);
    CHECK(h.session.result().round_trips == 2);
}

TEST_CASE("a ping under a millisecond says so") {
    Harness h;
    CHECK(h.session.Connected(100us, h.now) == GoldenBytes("client_hello"));
    h.now += 200us;
    h.Feed("server_hello");
    h.After(CheckSession::kInfoWait);
    CHECK(ServerCheckValue(h.session.result()) == "<1 ms");
}

TEST_CASE("idle and running checks read as such") {
    CHECK(ServerCheckValue({}) == "Test");
    CHECK(ServerCheckDetail({}).empty());
    const ServerCheck running{.state = State::kChecking, .server = "rooms.example"};
    CHECK(ServerCheckValue(running) == "Testing...");
    CHECK(ServerCheckDetail(running) == "Connecting to rooms.example...");
}

TEST_CASE("an address that isn't one, or nothing typed, fails at once") {
    CHECK(RunServerCheck("", "band3-test").error == "Type the Rooms server's address in first");
    CHECK(RunServerCheck("host:99999", "band3-test").error == "'host:99999' isn't an address (host or host:port)");
}

namespace {

#ifdef _WIN32
using Handle = SOCKET;
void Close(Handle s) { closesocket(s); }
#else
using Handle = int;
void Close(Handle s) { close(s); }
#endif

// a TCP listener on 127.0.0.1, on a port the system picks
Handle Listen(uint16_t& port) {
    REQUIRE_FALSE(band3::net::ResolveIPv4("127.0.0.1").empty());  // starts Winsock
    const Handle s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0);
    REQUIRE(listen(s, 1) == 0);
    uint32_t address = 0;
    REQUIRE(band3::net::BoundAddress(s, port, address));
    port = ntohs(port);
    return s;
}

Bytes ReadExactly(Handle s, size_t size) {
    Bytes bytes(size);
    size_t got = 0;
    while (got < size) {
        const int n = static_cast<int>(
            recv(s, reinterpret_cast<char*>(bytes.data() + got), static_cast<int>(size - got), 0));
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    bytes.resize(got);
    return bytes;
}

void Send(Handle s, const Bytes& bytes) {
    send(s, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
}

}  // namespace

TEST_CASE("a whole check over TCP: hello, info, and four echoes, never a login") {
    uint16_t port = 0;
    const Handle listener = Listen(port);
    Bytes hello;
    std::vector<Bytes> requests;
    Bytes after;
    std::thread server([&] {
        const Handle s = accept(listener, nullptr, nullptr);
        hello = ReadExactly(s, GoldenBytes("client_hello").size());
        Send(s, GoldenBytes("server_hello"));
        Send(s, GoldenBytes("server_info"));
        const size_t echo_size = Encode(EchoRequest{}).size();
        for (int i = 0; i < CheckSession::kEchoes; i++) {
            Bytes request = ReadExactly(s, echo_size);
            if (request.size() != echo_size) break;
            Bytes reply = request;
            reply[3] = static_cast<uint8_t>(ServerType::EchoReply);
            Send(s, reply);
            requests.push_back(std::move(request));
        }
        // whatever comes next, until the check hangs up: nothing
        after = ReadExactly(s, 1);
        Close(s);
    });
    const std::string address = "127.0.0.1:" + std::to_string(port);
    const ServerCheck r = RunServerCheck(address, "band3-test");
    server.join();
    Close(listener);

    CHECK(hello == GoldenBytes("client_hello"));
    REQUIRE(requests.size() == size_t(CheckSession::kEchoes));
    for (size_t i = 0; i < requests.size(); i++) CHECK(requests[i] == Encode(EchoRequest{uint32_t(i + 1)}));
    CHECK(after.empty());
    CHECK(r.state == State::kReachable);
    CHECK(r.version == "0.3.0");
    CHECK(r.round_trips == 2 + CheckSession::kEchoes);
    CHECK(r.address == address);
    CHECK(r.ping_ms < 100);
}

TEST_CASE("a check of a port nothing listens on says the connection was refused") {
    uint16_t port = 0;
    const Handle listener = Listen(port);
    Close(listener);
    const std::string address = "127.0.0.1:" + std::to_string(port);
    const ServerCheck r = RunServerCheck(address, "band3-test");
    CHECK(r.state == State::kFailed);
    // Windows retries a refused connect for a second or two before saying so
    CHECK(((r.error == address + " refused the connection") || (r.error == "no answer from " + address)));
}

TEST_CASE("a check started in the background is current until the next replaces it") {
    uint16_t port = 0;
    const Handle listener = Listen(port);
    std::thread server([&] {
        const Handle s = accept(listener, nullptr, nullptr);
        ReadExactly(s, GoldenBytes("client_hello").size());
        Send(s, GoldenBytes("server_hello"));
        // an older band3-rooms: nothing more until the check hangs up
        ReadExactly(s, 1);
        Close(s);
    });
    const std::string address = "127.0.0.1:" + std::to_string(port);
    StartServerCheck(address, "band3-test");
    CHECK(CurrentServerCheck().state == State::kChecking);
    CHECK(CurrentServerCheck().server == address);
    ServerCheck r = CurrentServerCheck();
    const auto deadline = Clock::now() + 10s;
    while (r.state == State::kChecking && Clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
        r = CurrentServerCheck();
    }
    server.join();
    Close(listener);
    CHECK(r.state == State::kReachable);
    CHECK_FALSE(r.told_version);
    CHECK(r.round_trips == 2);
}
