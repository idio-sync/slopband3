// Checks LAN Play's announcement codec and host list (src/Net/lan_play_protocol.cpp).

#include <doctest/doctest.h>
#include <chrono>
#include <cstring>
#include <limits>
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

TEST_CASE("Encode cuts a name on a UTF-8 character's boundary") {
    Announcement a = Sample();
    // nine two-byte characters, 18 bytes: the 8th would be split at 15
    a.name = "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9";
    auto got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name == a.name.substr(0, 14));

    // 13 letters and a three-byte euro sign, 16 bytes: the sign goes whole
    a.name = "abcdefghijklm\xE2\x82\xAC";
    got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name == "abcdefghijklm");

    // exactly 15 bytes ending in a whole character stays as it is
    a.name = "abcdefghijklm\xC3\xA9";
    got = Decode(Encode(a));
    REQUIRE(got.has_value());
    CHECK(got->name == a.name);
}

TEST_CASE("CleanText drops control characters and replaces broken UTF-8") {
    CHECK(CleanText("Player One") == "Player One");
    CHECK(CleanText("Zo\xC3\xAB") == "Zo\xC3\xAB");
    CHECK(CleanText("\x01" "Bad\x7Fname\n") == "Badname");
    // C1 controls (U+0080-U+009F) are control characters too
    CHECK(CleanText("a\xC2\x85" "b") == "ab");
    CHECK(CleanText("\xFFok") == "?ok");
    // a sequence cut short, an overlong one, a surrogate
    CHECK(CleanText("ab\xC3") == "ab?");
    CHECK(CleanText("\xC0\xAF") == "??");
    CHECK(CleanText("\xED\xA0\x80x") == "???x");
    CHECK(CleanText("\xF0\x9F\x8E\xB8") == "\xF0\x9F\x8E\xB8");
}

TEST_CASE("the host list cleans a name before keeping it") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    Announcement a = Named(2, "\x1B[31mRed\xFF");
    a.build = "b\x07uild";
    list.Heard(a, Ip(10, 0, 0, 2), t0);
    const auto hosts = list.Current(t0);
    REQUIRE(hosts.size() == 1);
    CHECK(hosts[0].announcement.name == "[31mRed?");
    CHECK(hosts[0].announcement.build == "build");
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

TEST_CASE("two games at one address are two hosts") {
    // two band3s on one PC share its address; each has its own session
    HostList list(1);
    const auto t0 = steady_clock::now();
    list.Heard(Named(2, "First"), Ip(192, 168, 1, 20), t0);
    list.Heard(Named(3, "Second"), Ip(192, 168, 1, 20), t0);
    CHECK(list.Current(t0).size() == 2);
}

TEST_CASE("the host list keeps at most 32 hosts") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    for (uint64_t session = 100; session < 140; ++session) {
        list.Heard(Named(session, "Host"), Ip(10, 0, 0, 2), t0);
    }
    const auto hosts = list.Current(t0);
    CHECK(hosts.size() == kMaxHosts);
    // the ones already listed stay: a flood of new sessions doesn't push them out
    CHECK(hosts.front().announcement.session == 100);
    // and a host already listed is still heard
    list.Heard(Named(100, "Renamed"), Ip(10, 0, 0, 2), t0 + milliseconds(500));
    bool renamed = false;
    for (const HostEntry& h : list.Current(t0 + milliseconds(500)))
        renamed |= h.announcement.name == "Renamed";
    CHECK(renamed);
}

TEST_CASE("the host list drops the expired as it hears, so a full list makes room") {
    HostList list(1);
    const auto t0 = steady_clock::now();
    for (uint64_t session = 100; session < 100 + kMaxHosts; ++session) {
        list.Heard(Named(session, "Old"), Ip(10, 0, 0, 2), t0);
    }
    // Current isn't asked in between: Heard itself drops the 32 gone quiet
    list.Heard(Named(500, "New"), Ip(10, 0, 0, 3), t0 + milliseconds(3000));
    const auto hosts = list.Current(t0 + milliseconds(3000));
    REQUIRE(hosts.size() == 1);
    CHECK(hosts[0].announcement.session == 500);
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

namespace {

GameInfo Hosting() {
    GameInfo game;
    game.online = true;
    game.players = 1;
    game.max_players = 4;
    game.name = "Host";
    return game;
}

}  // namespace

TEST_CASE("a game online with room in its band is announced") {
    CHECK(WhyNotAnnouncing(Hosting(), true, false, true).empty());
}

TEST_CASE("each reason not to announce is told") {
    GameInfo game = Hosting();
    CHECK(WhyNotAnnouncing(game, false, false, true) == "lan_play_announce is off");
    CHECK(WhyNotAnnouncing(game, true, true, true) == "this game joined another's band");
    CHECK(WhyNotAnnouncing(game, true, false, false) ==
          "this PC is on no network with a private address");
    game.in_song = true;
    CHECK(WhyNotAnnouncing(game, true, false, true) == "a song is playing");
    game = Hosting();
    game.players = 4;
    CHECK(WhyNotAnnouncing(game, true, false, true) == "the band is full");
    game = Hosting();
    game.online = false;
    CHECK(WhyNotAnnouncing(game, true, false, true) == "the game isn't online");
}

TEST_CASE("each reason not to announce has its kind, for the LAN list's top line") {
    GameInfo game = Hosting();
    CHECK(WhyUnannounced(game, true, false, true) == Unannounced::kNone);
    CHECK(WhyUnannounced(game, false, false, true) == Unannounced::kSettingOff);
    CHECK(WhyUnannounced(game, true, true, true) == Unannounced::kJoinedOther);
    CHECK(WhyUnannounced(game, true, false, false) == Unannounced::kNoPrivateNetwork);
    game.in_song = true;
    CHECK(WhyUnannounced(game, true, false, true) == Unannounced::kInSong);
    game = Hosting();
    game.players = 4;
    CHECK(WhyUnannounced(game, true, false, true) == Unannounced::kBandFull);
    game = Hosting();
    game.online = false;
    CHECK(WhyUnannounced(game, true, false, true) == Unannounced::kOffline);
    // the setting first: offline with it off is still the setting's doing
    CHECK(WhyUnannounced(game, false, false, true) == Unannounced::kSettingOff);
}

TEST_CASE("a join keeps the game from announcing until it leaves online") {
    JoinState join;
    const auto t0 = steady_clock::now();
    CHECK_FALSE(join.Joined());
    join.Note(Ip(192, 168, 1, 7), true, t0);
    CHECK(join.Joined());
    CHECK(join.LanGuest());
    CHECK(join.Address() == Ip(192, 168, 1, 7));

    join.Update(true, t0 + milliseconds(1000));
    // joining closes the game's online socket and opens it again at once: a
    // moment offline isn't leaving
    join.Update(false, t0 + milliseconds(2000));
    join.Update(true, t0 + milliseconds(3000));
    join.Update(false, t0 + milliseconds(10000));
    join.Update(false, t0 + milliseconds(12000));
    CHECK(join.Joined());
    join.Update(false, t0 + milliseconds(13000));
    CHECK_FALSE(join.Joined());
    CHECK_FALSE(join.LanGuest());
    CHECK(join.Address() == 0);
}

TEST_CASE("a join made offline waits for the game to go online") {
    JoinState join;
    const auto t0 = steady_clock::now();
    join.Note(Ip(10, 0, 0, 9), false, t0);
    // still offline, as the join waits up to 30 s for the game's online socket
    join.Update(false, t0 + milliseconds(20000));
    CHECK(join.Joined());
    join.Update(true, t0 + milliseconds(25000));
    join.Update(false, t0 + milliseconds(60000));
    CHECK(join.Joined());
    join.Update(false, t0 + milliseconds(63000));
    CHECK_FALSE(join.Joined());
}

TEST_CASE("a join whose game never went online is forgotten") {
    JoinState join;
    const auto t0 = steady_clock::now();
    join.Note(Ip(10, 0, 0, 9), false, t0);
    join.Update(false, t0 + milliseconds(39000));
    CHECK(join.Joined());
    join.Update(false, t0 + milliseconds(40000));
    CHECK_FALSE(join.Joined());
}

TEST_CASE("only a join from the LAN list makes a LAN guest") {
    JoinState join;
    const auto t0 = steady_clock::now();
    join.Note(Ip(10, 0, 0, 9), false, t0);
    CHECK(join.Joined());
    CHECK_FALSE(join.LanGuest());

    // the LAN join, then the same game seen again (the search's stand-in
    // resolving to it): still a LAN guest
    join.Note(Ip(10, 0, 0, 5), true, t0);
    join.Note(Ip(10, 0, 0, 5), false, t0);
    CHECK(join.LanGuest());
    // a join to another game by code or Discord isn't
    join.Note(Ip(10, 0, 0, 6), false, t0);
    CHECK_FALSE(join.LanGuest());
    CHECK(join.Address() == Ip(10, 0, 0, 6));
}

TEST_CASE("a bad datagram is logged once a minute per sender") {
    LogLimiter limit;
    const auto t0 = steady_clock::now();
    CHECK(limit.Allow(Ip(10, 0, 0, 1), t0));
    CHECK_FALSE(limit.Allow(Ip(10, 0, 0, 1), t0 + milliseconds(59000)));
    CHECK(limit.Allow(Ip(10, 0, 0, 2), t0 + milliseconds(1000)));
    CHECK(limit.Allow(Ip(10, 0, 0, 1), t0 + milliseconds(60000)));
}

TEST_CASE("a flood of senders doesn't grow the log limiter without bound") {
    LogLimiter limit;
    const auto t0 = steady_clock::now();
    int allowed = 0;
    for (uint32_t i = 0; i < 1000; ++i) allowed += limit.Allow(i + 1, t0) ? 1 : 0;
    CHECK(allowed == static_cast<int>(LogLimiter::kMaxSenders));
    // a minute on, there's room again
    CHECK(limit.Allow(5000, t0 + milliseconds(60000)));
}

TEST_CASE("a join turned away isn't a band joined") {
    JoinState join;
    const auto t0 = steady_clock::now();
    join.Note(Ip(10, 0, 0, 5), true, t0);
    join.Update(true, t0 + milliseconds(1000));
    join.Failed();
    CHECK_FALSE(join.Joined());
    CHECK_FALSE(join.LanGuest());
    // and with no join, nothing to forget
    join.Failed();
    CHECK_FALSE(join.Joined());
}

namespace {

band3::net::Interface Iface(uint32_t address, uint32_t netmask) {
    band3::net::Interface i;
    i.address = address;
    i.netmask = netmask;
    i.up = true;
    i.broadcast = true;
    return i;
}

constexpr uint32_t kAllOnes = 0xFFFFFFFFu;

}  // namespace

TEST_CASE("announcements go only to networks with a private address") {
    const uint32_t lan = Ip(192, 168, 1, 5), wifi = Ip(10, 0, 0, 7), public_ip = Ip(203, 0, 113, 9);
    const band3::net::Interface interfaces[] = {
        Iface(lan, Ip(255, 255, 255, 0)),
        Iface(wifi, Ip(255, 255, 255, 0)),
        Iface(public_ip, Ip(255, 255, 255, 0)),
    };
    // the default route is the private LAN: 255.255.255.255 leaves by it, and
    // the other private network gets its own broadcast; the public one nothing
    auto targets = AnnounceTargets(interfaces, lan);
    CHECK(targets == std::vector<uint32_t>{kAllOnes, Ip(10, 0, 0, 255)});

    // a public default route: no 255.255.255.255, which would leave by it
    targets = AnnounceTargets(interfaces, public_ip);
    CHECK(targets == std::vector<uint32_t>{Ip(192, 168, 1, 255), Ip(10, 0, 0, 255)});
}

TEST_CASE("no private network, no announcement") {
    const uint32_t public_ip = Ip(203, 0, 113, 9);
    const band3::net::Interface interfaces[] = {Iface(public_ip, Ip(255, 255, 255, 0))};
    CHECK(AnnounceTargets(interfaces, public_ip).empty());
    // no default route and no interfaces listed (Windows lists none)
    CHECK(AnnounceTargets({}, 0).empty());
    // Windows: a private default route alone
    CHECK(AnnounceTargets({}, Ip(192, 168, 1, 5)) == std::vector<uint32_t>{kAllOnes});
}

namespace {

ClockReply SampleReply() {
    ClockReply r;
    r.t0 = 1234567890123;
    r.t1 = -42;  // the host's clock is its own: any value
    r.t2 = 9876543210;
    r.host = {r.t2 - 15, 61234.5625, true, 12.75};
    return r;
}

}  // namespace

TEST_CASE("a clock request survives encoding") {
    const std::vector<uint8_t> packet = EncodeClockRequest({0x0102030405060708ll});
    const auto got = DecodeClockRequest(packet);
    REQUIRE(got.has_value());
    CHECK(got->t0 == 0x0102030405060708ll);
    // a negative time too
    CHECK(DecodeClockRequest(EncodeClockRequest({-5}))->t0 == -5);
}

TEST_CASE("a clock reply survives encoding") {
    const ClockReply sent = SampleReply();
    const auto got = DecodeClockReply(EncodeClockReply(sent));
    REQUIRE(got.has_value());
    CHECK(got->t0 == sent.t0);
    CHECK(got->t1 == sent.t1);
    CHECK(got->t2 == sent.t2);
    CHECK(got->host.host_us == sent.host.host_us);
    CHECK(got->host.song_ms == sent.host.song_ms);
    CHECK(got->host.playing);
    CHECK(got->host.audio_lag_ms == sent.host.audio_lag_ms);

    // not playing, before the audio (a negative song time)
    ClockReply quiet = sent;
    quiet.host.playing = false;
    quiet.host.song_ms = -2500.25;
    const auto back = DecodeClockReply(EncodeClockReply(quiet));
    REQUIRE(back.has_value());
    CHECK_FALSE(back->host.playing);
    CHECK(back->host.song_ms == -2500.25);
}

TEST_CASE("a cut clock packet is refused") {
    const std::vector<uint8_t> request = EncodeClockRequest({77});
    for (size_t size = 0; size < request.size(); ++size) {
        CHECK_FALSE(DecodeClockRequest(std::span<const uint8_t>(request.data(), size)));
    }
    const std::vector<uint8_t> reply = EncodeClockReply(SampleReply());
    for (size_t size = 0; size < reply.size(); ++size) {
        CHECK_FALSE(DecodeClockReply(std::span<const uint8_t>(reply.data(), size)));
    }
}

TEST_CASE("a request isn't a reply, nor an announcement either") {
    const std::vector<uint8_t> request = EncodeClockRequest({77});
    const std::vector<uint8_t> reply = EncodeClockReply(SampleReply());
    CHECK_FALSE(DecodeClockReply(request));
    CHECK_FALSE(DecodeClockRequest(reply));
    const std::vector<uint8_t> announcement = Encode(Sample());
    CHECK_FALSE(DecodeClockRequest(announcement));
    CHECK_FALSE(DecodeClockReply(announcement));
    CHECK_FALSE(Decode(request));
    CHECK_FALSE(Decode(reply));
}

TEST_CASE("a newer clock packet is refused; bytes after one are ignored") {
    std::vector<uint8_t> reply = EncodeClockReply(SampleReply());
    reply[4] = kVersion + 1;
    CHECK_FALSE(DecodeClockReply(reply));
    std::vector<uint8_t> request = EncodeClockRequest({77});
    request[4] = kVersion + 1;
    CHECK_FALSE(DecodeClockRequest(request));

    reply = EncodeClockReply(SampleReply());
    reply.push_back(0xAB);
    CHECK(DecodeClockReply(reply).has_value());
    request = EncodeClockRequest({77});
    request.push_back(0xAB);
    CHECK(DecodeClockRequest(request).has_value());
}

TEST_CASE("LAN Play takes datagrams only from private addresses") {
    CHECK(AcceptDatagram(Ip(192, 168, 1, 5), 9110));
    CHECK(AcceptDatagram(Ip(10, 1, 2, 3), 50000));
    CHECK(AcceptDatagram(Ip(100, 64, 0, 9), 1));
    // two games on one PC
    CHECK(AcceptDatagram(Ip(127, 0, 0, 1), 9110));
    CHECK(AcceptDatagram(Ip(127, 8, 0, 1), 9110));
    // the internet, a spoofed broadcast or nothing at all, and no port to answer
    CHECK_FALSE(AcceptDatagram(Ip(8, 8, 8, 8), 9110));
    CHECK_FALSE(AcceptDatagram(Ip(203, 0, 113, 7), 41234));
    CHECK_FALSE(AcceptDatagram(Ip(255, 255, 255, 255), 9110));
    CHECK_FALSE(AcceptDatagram(0, 9110));
    CHECK_FALSE(AcceptDatagram(Ip(192, 168, 1, 5), 0));
}

namespace {

std::optional<ClockReply> RoundTrip(double song_ms, double audio_lag_ms) {
    ClockReply r = SampleReply();
    r.host.song_ms = song_ms;
    r.host.audio_lag_ms = audio_lag_ms;
    return DecodeClockReply(EncodeClockReply(r));
}

}  // namespace

TEST_CASE("a clock reply with a song time or audio lag no game has is refused") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CHECK_FALSE(RoundTrip(nan, 0));
    CHECK_FALSE(RoundTrip(inf, 0));
    CHECK_FALSE(RoundTrip(-inf, 0));
    CHECK_FALSE(RoundTrip(1000.0, nan));
    CHECK_FALSE(RoundTrip(1000.0, inf));
    // past 10^7 ms (2.8 hours) of song, or a second of audio lag
    CHECK_FALSE(RoundTrip(1.0e7 + 1, 0));
    CHECK_FALSE(RoundTrip(-1.0e7 - 1, 0));
    CHECK_FALSE(RoundTrip(0, 1000.5));
    CHECK_FALSE(RoundTrip(0, -1000.5));
    // the edges are kept
    CHECK(RoundTrip(1.0e7, 1000.0));
    CHECK(RoundTrip(-1.0e7, -1000.0));
    CHECK(RoundTrip(-2500.0, 0));
}

TEST_CASE("a clock reply counts only if it answers a request sent in the last second") {
    const int64_t now = 50000000;
    CHECK(ReplyInTime(now - 1500, now));
    CHECK(ReplyInTime(now, now));
    CHECK(ReplyInTime(now - 999999, now));
    // a second or more old, or sent from the future
    CHECK_FALSE(ReplyInTime(now - 1000000, now));
    CHECK_FALSE(ReplyInTime(now + 1, now));
    // a forged t0 at either end of the clock, which a subtraction would overflow on
    CHECK_FALSE(ReplyInTime(std::numeric_limits<int64_t>::min(), now));
    CHECK_FALSE(ReplyInTime(std::numeric_limits<int64_t>::max(), now));
    CHECK_FALSE(ReplyInTime(std::numeric_limits<int64_t>::min(), -now));
}

TEST_CASE("a LAN guest listens to its host only while the host answers") {
    const int64_t now = 100000000;
    // listening: a LAN guest without lan_guest_audio, whose host answered lately
    CHECK(WhyNotListening(true, false, 41234, now - 100000, now, std::nullopt).empty());
    CHECK(WhyNotListening(true, false, 41234, now - 5000000, now, std::nullopt).empty());
    // each reason, as stage 1 plays: its own sound and clock
    CHECK(WhyNotListening(false, false, 41234, now, now, std::nullopt) ==
          "this game isn't a LAN guest");
    CHECK(WhyNotListening(true, true, 41234, now, now, std::nullopt) == "lan_guest_audio is on");
    CHECK(WhyNotListening(true, false, 0, now, now, std::nullopt) ==
          "the host announced no clock port");
    CHECK(WhyNotListening(true, false, 41234, std::nullopt, now, std::nullopt) ==
          "no clock reply from the host yet");
    CHECK(WhyNotListening(true, false, 41234, now - 5000001, now, std::nullopt) ==
          "no clock reply from the host for 5 s");
    CHECK(WhyNotListening(true, false, 41234, now, now, 12345.0) ==
          "the host's song is 12.3 s away");
    CHECK(WhyNotListening(true, false, 41234, now, now, -3000.0) ==
          "the host's song is 3.0 s away");
}