// Checks the song names band3 tells band3-rooms (src/Net/song_names.cpp): the
// report's session packet by packet, the queue's batching and retries, and a
// whole report over this machine's loopback against a scripted server.

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include "src/Net/native_socket.h"
#include "src/Net/song_names.h"
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace band3::song_names;
using namespace band3::rooms;
using namespace std::chrono_literals;

namespace {

using Clock = ReportSession::Clock;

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

const SongName kFirstDate{1005740, "First Date", "blink-182"};
const SongName kPreacher{2136648770, "Son of a Preacher Man", "Dusty Springfield"};

Bytes Cat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

// a report and its clock, which only moves when told
struct Harness {
    ReportSession session{"band3-test", {kFirstDate, kPreacher}};
    Clock::time_point now{};
    Bytes Feed(const Bytes& bytes) { return session.Received(bytes.data(), bytes.size(), now); }
};

Bytes InfoWith(uint32_t features) { return Encode(ServerInfo{features, "v0.5.0"}); }

}  // namespace

TEST_CASE("band3-rooms that takes names gets them all after its info, with no login") {
    Harness h;
    CHECK(h.session.Connected(h.now) == GoldenBytes("client_hello"));
    CHECK(h.Feed(GoldenBytes("server_hello")).empty());
    CHECK_FALSE(h.session.Over());
    const Bytes out = h.Feed(InfoWith(kFeaturePortCheck | kFeatureEcho | kFeatureSongNames));
    CHECK(out == Cat({GoldenBytes("song_name"), Encode(kPreacher)}));
    CHECK(h.session.outcome() == Outcome::kSent);
}

TEST_CASE("the hello and the info in one piece work as well") {
    Harness h;
    h.session.Connected(h.now);
    const Bytes out = h.Feed(Cat({GoldenBytes("server_hello"), InfoWith(kFeatureSongNames)}));
    CHECK(out.size() == 2 * Encode(kFirstDate).size());
    CHECK(h.session.outcome() == Outcome::kSent);
}

TEST_CASE("a band3-rooms without song names, or any other Rooms server, is sent none") {
    SUBCASE("band3-rooms without them") {
        Harness h;
        h.session.Connected(h.now);
        h.Feed(GoldenBytes("server_hello"));
        CHECK(h.Feed(GoldenBytes("server_info")).empty());
        CHECK(h.session.outcome() == Outcome::kNotTaken);
        CHECK(h.session.error() == "band3-rooms 0.3.0 doesn't take song names");
    }
    SUBCASE("a server that says nothing after its hello") {
        Harness h;
        h.session.Connected(h.now);
        h.Feed(GoldenBytes("server_hello"));
        h.now += ReportSession::kInfoWait - 1ms;
        h.session.Tick(h.now);
        CHECK_FALSE(h.session.Over());
        h.now += 1ms;
        h.session.Tick(h.now);
        CHECK(h.session.outcome() == Outcome::kNotTaken);
    }
    SUBCASE("one that turns band3 away") {
        Harness h;
        h.session.Connected(h.now);
        h.Feed(Encode(ServerHello{false, true, {}}));
        CHECK(h.session.outcome() == Outcome::kNotTaken);
    }
    SUBCASE("something that isn't Rooms") {
        Harness h;
        h.session.Connected(h.now);
        const Bytes http{'H', 'T', 'T', 'P', '/', '1', '.', '1'};
        h.Feed(http);
        CHECK(h.session.outcome() == Outcome::kNotTaken);
    }
}

TEST_CASE("no answer, or a hang-up before the hello, is a failure to try again") {
    SUBCASE("no answer") {
        Harness h;
        h.session.Connected(h.now);
        h.now += ReportSession::kAnswerWait;
        h.session.Tick(h.now);
        CHECK(h.session.outcome() == Outcome::kFailed);
    }
    SUBCASE("a hang-up") {
        Harness h;
        h.session.Connected(h.now);
        h.session.Closed();
        CHECK(h.session.outcome() == Outcome::kFailed);
    }
}

TEST_CASE("a ping while waiting for the info is answered") {
    Harness h;
    h.session.Connected(h.now);
    h.Feed(GoldenBytes("server_hello"));
    CHECK(h.Feed(GoldenBytes("ping")) == GoldenBytes("pong"));
    CHECK_FALSE(h.session.Over());
}

TEST_CASE("the queue gathers names, sends each ID once, and retries a failure") {
    Queue q;
    const Clock::time_point t0{};
    q.Add(kFirstDate, t0);
    CHECK_FALSE(q.TakeDue(t0));
    q.Add(kPreacher, t0 + 1s);
    // a newer name for a waiting ID replaces it
    q.Add(SongName{1005740, "First Date (Live)", "blink-182"}, t0 + 2s);
    // nothing without an ID or a name
    q.Add(SongName{0, "x", "y"}, t0);
    q.Add(SongName{5, "", "y"}, t0);
    REQUIRE(q.NextDue());
    CHECK(*q.NextDue() == t0 + Queue::kBatchDelay);
    auto batch = q.TakeDue(t0 + Queue::kBatchDelay);
    REQUIRE(batch);
    REQUIRE(batch->size() == 2);
    CHECK((*batch)[0].title == "First Date (Live)");
    CHECK((*batch)[1].song_id == kPreacher.song_id);
    // one report at a time
    q.Add(SongName{7, "Seven", "Band"}, t0 + 6s);
    CHECK_FALSE(q.TakeDue(t0 + 1h));

    // a failure goes again a minute on
    q.Finish(Outcome::kFailed, t0 + 10s);
    CHECK_FALSE(q.TakeDue(t0 + 10s + Queue::kRetryDelay - 1s));
    batch = q.TakeDue(t0 + 10s + Queue::kRetryDelay);
    REQUIRE(batch);
    CHECK(batch->size() == 3);
    q.Finish(Outcome::kSent, t0 + 2min);
    // sent IDs don't go again
    q.Add(kFirstDate, t0 + 3min);
    q.Add(SongName{7, "Seven", "Band"}, t0 + 3min);
    CHECK_FALSE(q.NextDue());
}

TEST_CASE("the queue gives up after its tries, and on a server that doesn't take names") {
    Queue q;
    const Clock::time_point t0{};
    q.Add(kFirstDate, t0);
    auto now = t0 + Queue::kBatchDelay;
    for (int i = 0; i < Queue::kTries; i++) {
        auto batch = q.TakeDue(now);
        REQUIRE(batch);
        q.Finish(Outcome::kFailed, now);
        now += Queue::kRetryDelay;
    }
    CHECK_FALSE(q.TakeDue(now + 1h));
    CHECK_FALSE(q.NotTaken());
    // given up on, not sent: it can be queued again
    q.Add(kFirstDate, now);
    REQUIRE(q.TakeDue(now + Queue::kBatchDelay));
    q.Finish(Outcome::kNotTaken, now);
    CHECK(q.NotTaken());
    q.Add(kPreacher, now);
    CHECK_FALSE(q.TakeDue(now + 1h));
}

TEST_CASE("a batch is at most 64 names") {
    Queue q;
    const Clock::time_point t0{};
    for (uint32_t i = 1; i <= 70; i++) q.Add(SongName{i, "t", "a"}, t0);
    auto batch = q.TakeDue(t0 + Queue::kBatchDelay);
    REQUIRE(batch);
    CHECK(batch->size() == Queue::kMaxBatch);
    q.Finish(Outcome::kSent, t0 + 6s);
    batch = q.TakeDue(t0 + 6s + Queue::kBatchDelay);
    REQUIRE(batch);
    CHECK(batch->size() == 6);
}

namespace {

#ifdef _WIN32
using Handle = SOCKET;
void Close(Handle s) { closesocket(s); }
#else
using Handle = int;
void Close(Handle s) { close(s); }
#endif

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

TEST_CASE("a whole report over TCP: hello, info, the names, then a clean hang-up") {
    uint16_t port = 0;
    const Handle listener = Listen(port);
    Bytes hello, names, after;
    std::thread server([&] {
        const Handle s = accept(listener, nullptr, nullptr);
        hello = ReadExactly(s, GoldenBytes("client_hello").size());
        Send(s, GoldenBytes("server_hello"));
        Send(s, InfoWith(kFeatureSongNames));
        names = ReadExactly(s, 2 * Encode(kFirstDate).size());
        // band3 half-closes: the read ends with nothing more
        after = ReadExactly(s, 1);
        Close(s);
    });
    const Result r = Report("127.0.0.1", port, "band3-test", {kFirstDate, kPreacher});
    server.join();
    Close(listener);
    CHECK(hello == GoldenBytes("client_hello"));
    CHECK(names == Cat({GoldenBytes("song_name"), Encode(kPreacher)}));
    CHECK(after.empty());
    CHECK(r.outcome == Outcome::kSent);
}

TEST_CASE("a report to a port nothing listens on fails") {
    uint16_t port = 0;
    const Handle listener = Listen(port);
    Close(listener);
    const Result r = Report("127.0.0.1", port, "band3-test", {kFirstDate});
    CHECK(r.outcome == Outcome::kFailed);
    CHECK_FALSE(r.error.empty());
}
