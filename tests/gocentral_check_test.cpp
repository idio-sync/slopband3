// Checks Settings' Test connection for the GoCentral server
// (src/Net/gocentral_check.cpp): its PRUDP v0 SYN and the answers it reads, and
// a whole check over this machine's loopback against a scripted server that
// answers as nex-go does.

#include <doctest/doctest.h>
#include <atomic>
#include <string>
#include <thread>
#include "src/Net/gocentral_check.h"
#include "src/Net/liveless_rooms_socket.h"

using namespace band3::gocentral;
using namespace band3::rooms::sockets;

namespace {

// nex-go's acknowledgement of a SYN: ports swapped, SYN with the ACK flag, the
// sequence back, and the server's connection signature
Bytes Acknowledgement(const Bytes& syn, const std::string& key = kXbox360AccessKey) {
    Bytes ack = {syn[1], syn[0], uint8_t(0 | 0x1 << 3), 0, syn[10], syn[11], syn[12], syn[13],
                 syn[8], syn[9], 0x12, 0x34, 0x56, 0x78};
    ack.push_back(Checksum(ack.data(), ack.size(), key));
    return ack;
}

// a UDP server on loopback that answers each datagram with `answer`
struct ScriptedServer {
    socket_t s = kNoSocket;
    uint16_t port = 0;
    std::atomic<bool> stop{false};
    std::atomic<int> received{0};
    std::thread thread;

    explicit ScriptedServer(std::function<Bytes(const Bytes&)> answer) {
        REQUIRE(StartWinsock());
        s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        REQUIRE(s != kNoSocket);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        REQUIRE(bind(s, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) == 0);
#ifdef _WIN32
        int length = sizeof(at);
#else
        socklen_t length = sizeof(at);
#endif
        getsockname(s, reinterpret_cast<sockaddr*>(&at), &length);
        port = ntohs(at.sin_port);
        REQUIRE(SetNonBlocking(s));
        thread = std::thread([this, answer = std::move(answer)] {
            using namespace std::chrono_literals;
            while (!stop) {
                if (Wait(s, false, 10ms) != Ready::kYes) continue;
                uint8_t buffer[1500];
                sockaddr_in from{};
#ifdef _WIN32
                int from_length = sizeof(from);
#else
                socklen_t from_length = sizeof(from);
#endif
                const int n = static_cast<int>(recvfrom(s, reinterpret_cast<char*>(buffer), sizeof(buffer), 0,
                                                        reinterpret_cast<sockaddr*>(&from), &from_length));
                if (n <= 0) continue;
                ++received;
                const Bytes reply = answer(Bytes(buffer, buffer + n));
                if (!reply.empty()) {
                    sendto(s, reinterpret_cast<const char*>(reply.data()), static_cast<int>(reply.size()), 0,
                           reinterpret_cast<const sockaddr*>(&from), from_length);
                }
            }
        });
    }
    ~ScriptedServer() {
        stop = true;
        thread.join();
        CloseSocket(s);
    }
};

}  // namespace

TEST_CASE("gocentral check: the SYN is the game's, checksummed with the Xbox 360's key") {
    const Bytes syn = SynPacket(0x04030201);
    REQUIRE(syn.size() == 15);
    CHECK(syn[0] == 0x3F);  // from the game's port
    CHECK(syn[1] == 0x31);  // to the server's
    CHECK(syn[2] == 0x20);  // SYN, asking to be acknowledged
    CHECK(syn[3] == 0);
    CHECK(syn[10] == 0x01);
    CHECK(syn[13] == 0x04);
    CHECK(syn[14] == Checksum(syn.data(), 14, kXbox360AccessKey));
    // nex-go's sum, worked by hand: the key's bytes, the tail's, and the
    // words' sum's. Words: 0x04030201, whose bytes make 10; tail 5+6 = 11;
    // key "ab" = 97+98
    const uint8_t data[] = {1, 2, 3, 4, 5, 6};
    CHECK(Checksum(data, sizeof(data), "ab") == uint8_t((10 + 11 + 97 + 98) & 0xFF));
}

TEST_CASE("gocentral check: reads nex-go's acknowledgement, and tells another key apart") {
    const Bytes syn = SynPacket(0xA1B2C3D4);
    const Bytes ack = Acknowledgement(syn);
    CHECK(ReadAnswer(ack.data(), ack.size()) == Answer::kAcknowledged);
    // what rockband.idiosynchronic.com's GoCentral (nex-go db28c30) sent back
    // to a SYN on 2026-11-29
    const Bytes real = {0x31, 0x3f, 0x08, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01};
    CHECK(ReadAnswer(real.data(), real.size()) == Answer::kAcknowledged);
    const Bytes wii = Acknowledgement(syn, "e97dc2ce9904698f84cae429a41b328a");
    CHECK(ReadAnswer(wii.data(), wii.size()) == Answer::kOtherKey);
    // not answers: the SYN itself, a ping, something short
    CHECK(ReadAnswer(syn.data(), syn.size()) == Answer::kNone);
    Bytes ping = ack;
    ping[2] = 0x04 | 0x1 << 3;
    CHECK(ReadAnswer(ping.data(), ping.size()) == Answer::kNone);
    CHECK(ReadAnswer(ack.data(), 3) == Answer::kNone);
}

TEST_CASE("gocentral check: a server that acknowledges is reachable, with a ping") {
    ScriptedServer server([](const Bytes& in) {
        return ReadAnswer(in.data(), in.size()) == Answer::kNone && in.size() == 15 ? Acknowledgement(in) : Bytes{};
    });
    const ServerCheck check = RunServerCheck("127.0.0.1", server.port);
    CHECK(check.state == ServerCheck::State::kReachable);
    CHECK(check.round_trips == 3);
    CHECK(check.address == "127.0.0.1:" + std::to_string(server.port));
    CHECK(ServerCheckValue(check).ends_with("ms"));
    CHECK(ServerCheckDetail(check).find("answered as a GoCentral server") != std::string::npos);
}

TEST_CASE("gocentral check: a server for another console fails, saying so") {
    ScriptedServer server([](const Bytes& in) { return Acknowledgement(in, "bfa620c57c2d3bcdf4362a6fa6418e58"); });
    const ServerCheck check = RunServerCheck("127.0.0.1", server.port);
    CHECK(check.state == ServerCheck::State::kFailed);
    CHECK(check.error.find("another console") != std::string::npos);
}

TEST_CASE("gocentral check: silence and a closed port both fail") {
    {
        ScriptedServer server([](const Bytes&) { return Bytes{}; });
        const ServerCheck check = RunServerCheck("127.0.0.1", server.port);
        CHECK(check.state == ServerCheck::State::kFailed);
        CHECK(server.received == 3);
        CHECK(check.error.find("No answer") != std::string::npos);
    }
    // a port nothing listens on: bound, then closed
    uint16_t closed_port = 0;
    {
        ScriptedServer gone([](const Bytes&) { return Bytes{}; });
        closed_port = gone.port;
    }
    const ServerCheck check = RunServerCheck("127.0.0.1", closed_port);
    CHECK(check.state == ServerCheck::State::kFailed);
    CHECK(check.error.find("nothing answers") != std::string::npos);
}

TEST_CASE("gocentral check: what it won't try") {
    CHECK(RunServerCheck("").state == ServerCheck::State::kFailed);
    const ServerCheck port = RunServerCheck("example.com:1234");
    CHECK(port.state == ServerCheck::State::kFailed);
    CHECK(port.error.find("port 7020") != std::string::npos);
}
