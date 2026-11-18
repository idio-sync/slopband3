// Checks LAN Play's announcement codec and host list (src/Net/lan_play_protocol.cpp).

#include <doctest/doctest.h>
#include <chrono>
#include <cstring>
#include "src/Net/lan_play_protocol.h"

using namespace band3::lan;
using std::chrono::milliseconds;
using std::chrono::steady_clock;

namespace {

// a.b.c.d as it sits in a network-order uint32_t, whatever the host's byte order
uint32_t Ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    const uint8_t bytes[4] = {a, b, c, d};
    uint32_t address;
    std::memcpy(&address, bytes, 4);
    return address;
}

Announcement Sample() {
    Announcement a;
    a.session = 0x0123456789ABCDEFull;
    a.name = "Player One";
    a.liveless_port = 9103;
    a.clock_port = 41234;
    a.build = "band3-20261118-605ba6b";
    a.players = 2;
    a.max_players = 4;
    return a;
}

Announcement Named(uint64_t session, const char* name) {
    Announcement a = Sample();
    a.session = session;
    a.name = name;
    return a;
}

}  // namespace

TEST_CASE("an announcement survives Encode and Decode") {
    const Announcement sent = Sample();
    const auto got = Decode(Encode(sent));
    REQUIRE(got.has_value());
    CHECK(got->session == sent.session);
    CHECK(got->name == sent.name);
    CHECK(got->liveless_port == sent.liveless_port);
    CHECK(got->clock_port == sent.clock_port);
    CHECK(got->build == sent.build);
    CHECK(got->players == sent.players);
    CHECK(got->max_players == sent.max_players);
}

TEST_CASE("empty strings and the longest ones round-trip") {
    Announcement a;
    auto got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name.empty());
    CHECK(got->build.empty());

    a.name = std::string(15, 'n');
    a.build = std::string(47, 'b');
    got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name == a.name);
    CHECK(got->build == a.build);
}

TEST_CASE("Encode cuts a string that is too long") {
    Announcement a = Sample();
    a.name = std::string(40, 'n');
    a.build = std::string(100, 'b');
    const auto got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name == std::string(15, 'n'));
    CHECK(got->build == std::string(47, 'b'));
}

TEST_CASE("the packet starts with the magic") {
    const auto bytes = Encode(Sample());
    REQUIRE(bytes.size() > 5);
    CHECK(bytes[0] == 'B');
    CHECK(bytes[1] == '3');
    CHECK(bytes[2] == 'L');
    CHECK(bytes[3] == 'N');
    CHECK(bytes[4] == kVersion);
}

TEST_CASE("Decode rejects a wrong magic") {
    auto bytes = Encode(Sample());
    bytes[0] ^= 0xFF;
    CHECK_FALSE(Decode(bytes).has_value());
}

TEST_CASE("Decode rejects a version above ours") {
    auto bytes = Encode(Sample());
    bytes[4] = kVersion + 1;
    CHECK_FALSE(Decode(bytes).has_value());
}

TEST_CASE("Decode rejects a truncated packet at every length") {
    const auto bytes = Encode(Sample());
    for (size_t length = 0; length < bytes.size(); ++length) {
        CAPTURE(length);
        CHECK_FALSE(Decode(std::span<const uint8_t>(bytes.data(), length)).has_value());
    }
    CHECK(Decode(bytes).has_value());
}

TEST_CASE("Decode rejects a name over 15 bytes") {
    // Encode cuts to 15, so lengthen the name in the packet by hand: its length
    // byte follows the 4 magic, version, 8 session, 2+2 ports and 2 player bytes.
    Announcement a;
    a.name = std::string(15, 'n');
    auto bytes = Encode(a);
    constexpr size_t kNameLength = 4 + 1 + 8 + 2 + 2 + 2;
    REQUIRE(bytes[kNameLength] == 15);
    bytes[kNameLength] = 16;
    bytes.insert(bytes.begin() + kNameLength + 1 + 15, 'x');
    CHECK_FALSE(Decode(bytes).has_value());
}

TEST_CASE("Decode rejects a build over 47 bytes") {
    Announcement a;
    a.build = std::string(47, 'b');
    auto bytes = Encode(a);
    const size_t build_length = bytes.size() - 1 - 47;
    REQUIRE(bytes[build_length] == 47);
    bytes[build_length] = 48;
    bytes.push_back('x');
    CHECK_FALSE(Decode(bytes).has_value());
}

TEST_CASE("Decode accepts trailing bytes a newer version may add") {
    auto bytes = Encode(Sample());
    bytes.push_back(0x7F);
    CHECK(Decode(bytes).has_value());
}

TEST_CASE("PrivateAddress covers the LAN ranges and loopback") {
    CHECK(PrivateAddress(Ip(10, 0, 0, 1)));
    CHECK(PrivateAddress(Ip(172, 16, 0, 0)));
    CHECK(PrivateAddress(Ip(172, 31, 255, 255)));
    CHECK(PrivateAddress(Ip(192, 168, 1, 5)));
    CHECK(PrivateAddress(Ip(100, 64, 0, 1)));
    CHECK(PrivateAddress(Ip(100, 127, 255, 255)));
    CHECK(PrivateAddress(Ip(127, 0, 0, 1)));

    CHECK_FALSE(PrivateAddress(Ip(172, 15, 255, 255)));
    CHECK_FALSE(PrivateAddress(Ip(172, 32, 0, 1)));
    CHECK_FALSE(PrivateAddress(Ip(8, 8, 8, 8)));
    CHECK_FALSE(PrivateAddress(Ip(100, 63, 255, 255)));
    CHECK_FALSE(PrivateAddress(Ip(100, 128, 0, 1)));
    CHECK_FALSE(PrivateAddress(Ip(192, 169, 0, 1)));
    CHECK_FALSE(PrivateAddress(0));
}

TEST_CASE("the host list ignores its own session") {
    HostList list(7);
    const auto t0 = steady_clock::now();
    list.Heard(Named(7, "Me"), Ip(192, 168, 1, 2), t0);
    CHECK(list.Current(t0).empty());
}

TEST_CASE("the host list keeps one entry per session, the latest") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    list.Heard(Named(2, "Old"), Ip(192, 168, 1, 10), t0);
    list.Heard(Named(2, "New"), Ip(192, 168, 1, 11), t0 + milliseconds(1000));

    const auto hosts = list.Current(t0 + milliseconds(1500));
    REQUIRE(hosts.size() == 1);
    CHECK(hosts[0].announcement.name == "New");
    CHECK(hosts[0].address == Ip(192, 168, 1, 11));
    CHECK(hosts[0].heard == t0 + milliseconds(1000));
}

TEST_CASE("the host list drops an entry 3 s after it was heard") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    list.Heard(Named(2, "Host"), Ip(10, 0, 0, 2), t0);
    CHECK(list.Current(t0 + milliseconds(2999)).size() == 1);
    CHECK(list.Current(t0 + milliseconds(3000)).empty());
    // and stays gone
    CHECK(list.Current(t0 + milliseconds(3001)).empty());
}

TEST_CASE("a fresh announcement keeps a host from expiring") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    list.Heard(Named(2, "Host"), Ip(10, 0, 0, 2), t0);
    list.Heard(Named(2, "Host"), Ip(10, 0, 0, 2), t0 + milliseconds(2000));
    CHECK(list.Current(t0 + milliseconds(4000)).size() == 1);
    CHECK(list.Current(t0 + milliseconds(5000)).empty());
}

TEST_CASE("the host list is sorted by name") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    list.Heard(Named(5, "Charlie"), Ip(10, 0, 0, 5), t0);
    list.Heard(Named(3, "Alice"), Ip(10, 0, 0, 3), t0);
    list.Heard(Named(4, "Bob"), Ip(10, 0, 0, 4), t0);

    const auto hosts = list.Current(t0);
    REQUIRE(hosts.size() == 3);
    CHECK(hosts[0].announcement.name == "Alice");
    CHECK(hosts[1].announcement.name == "Bob");
    CHECK(hosts[2].announcement.name == "Charlie");
}
