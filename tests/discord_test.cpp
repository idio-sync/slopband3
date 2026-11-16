// Checks Discord's Ask to Join (src/Net/discord_join.cpp): the join secret and
// every secret it turns down, when a host can be joined, the request queue,
// reading what Discord sends; and what band3 sends it (discord_format.cpp):
// the activity with and without the party and secret, and the commands.

#include <doctest/doctest.h>
#include <cstring>
#include "src/Net/discord.h"
#include "src/Net/discord_join.h"
#include "src/Net/json.h"

namespace dj = band3::discord_join;
namespace detail = band3::discord::detail;

namespace {

// dotted text to network order, as the secret's addresses are kept
uint32_t Ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    const uint8_t bytes[4] = {a, b, c, d};
    uint32_t address;
    std::memcpy(&address, bytes, sizeof(address));
    return address;
}

dj::HostState Joinable() {
    dj::HostState state;
    state.join_setting = true;
    state.liveless = true;
    state.players = 1;
    state.public_ipv4 = Ip(203, 0, 113, 5);
    return state;
}

dj::Request At(std::string id, std::string name, dj::Clock::time_point when) {
    return {std::move(id), std::move(name), when};
}

}  // namespace

TEST_CASE("a join secret carries the public address, port and local address") {
    const dj::Secret secret{Ip(203, 0, 113, 5), 9103, Ip(192, 168, 1, 20)};
    const std::string text = dj::EncodeSecret(secret);
    CHECK(text == "b3j1:203.0.113.5:9103:192.168.1.20");
    CHECK(text.size() <= dj::kMaxSecretLength);
    const auto back = dj::DecodeSecret(text);
    REQUIRE(back);
    CHECK(back->public_ipv4 == secret.public_ipv4);
    CHECK(back->port == 9103);
    CHECK(back->local_ipv4 == secret.local_ipv4);
    // the longest one fits Discord's 128 characters
    CHECK(dj::EncodeSecret({Ip(255, 255, 255, 255), 65535, Ip(255, 255, 255, 255)}).size() <=
          dj::kMaxSecretLength);
    CHECK(dj::DecodeSecret("b3j1:1.2.3.4:1:5.6.7.8"));
    CHECK(dj::DecodeSecret("b3j1:1.2.3.4:65535:5.6.7.8"));
}

TEST_CASE("a join secret band3 didn't make is turned down") {
    for (const char* bad : {
             "",
             "b3j1",
             "b3j2:203.0.113.5:9103:192.168.1.20",       // another version
             "B3J1:203.0.113.5:9103:192.168.1.20",
             "b3j1:0.0.0.0:9103:192.168.1.20",           // an address of 0
             "b3j1:203.0.113.5:9103:0.0.0.0",
             "b3j1:203.0.113.5:0:192.168.1.20",          // ports outside 1-65535
             "b3j1:203.0.113.5:65536:192.168.1.20",
             "b3j1:203.0.113.5:99999:192.168.1.20",
             "b3j1:203.0.113.5:-1:192.168.1.20",
             "b3j1:203.0.113.5:+80:192.168.1.20",
             "b3j1:203.0.113.5: 80:192.168.1.20",
             "b3j1:203.0.113.5:9103",                    // parts missing or extra
             "b3j1:203.0.113.5:9103:192.168.1.20:x",
             "b3j1:203.0.113:9103:192.168.1.20",         // not dotted quads
             "b3j1:203.0.113.256:9103:192.168.1.20",
             "b3j1:203.0.113.5.6:9103:192.168.1.20",
             "b3j1:203.0..5:9103:192.168.1.20",
             "b3j1:host.example:9103:192.168.1.20",
             "b3j1:203.0.113.5:9103:192.168.1.20 ",
             "b3j1:0203.0.113.5:9103:192.168.1.20",
         }) {
        INFO(bad);
        CHECK_FALSE(dj::DecodeSecret(bad));
    }
    // longer than Discord takes
    CHECK_FALSE(dj::DecodeSecret("b3j1:1.2.3.4:9103:5.6.7.8" + std::string(200, ' ')));
}

TEST_CASE("a joiner behind the host's router goes to its local address") {
    const dj::Secret host{Ip(203, 0, 113, 5), 9103, Ip(192, 168, 1, 20)};
    CHECK(dj::JoinAddress(host, Ip(203, 0, 113, 5)) == Ip(192, 168, 1, 20));
    CHECK(dj::JoinAddress(host, Ip(198, 51, 100, 7)) == Ip(203, 0, 113, 5));
    // not knowing its own public address, it takes the public one
    CHECK(dj::JoinAddress(host, 0) == Ip(203, 0, 113, 5));
}

TEST_CASE("friends can ask to join a host in the menus with room in the band and a public address") {
    CHECK(dj::WhyNotJoinable(Joinable()).empty());
    dj::HostState three = Joinable();
    three.players = 3;
    CHECK(dj::WhyNotJoinable(three).empty());
    // nobody counted yet is room enough
    dj::HostState none = Joinable();
    none.players = 0;
    CHECK(dj::WhyNotJoinable(none).empty());
}

TEST_CASE("each thing a host needs, missing, stops friends asking to join") {
    dj::HostState s = Joinable();
    s.join_setting = false;
    CHECK(dj::WhyNotJoinable(s) == "discord_join is off");
    s = Joinable();
    s.liveless = false;
    CHECK(dj::WhyNotJoinable(s) == "liveless is off");
    s = Joinable();
    s.refused = true;
    CHECK(dj::WhyNotJoinable(s) == "Discord refused the join events");
    s = Joinable();
    s.in_song = true;
    CHECK(dj::WhyNotJoinable(s) == "a song is playing");
    s = Joinable();
    s.players = 4;
    CHECK(dj::WhyNotJoinable(s) == "the band is full");
    s = Joinable();
    s.public_ipv4 = 0;
    CHECK(dj::WhyNotJoinable(s).starts_with("no public address"));
}

TEST_CASE("join requests wait in the order they came, and run out after 30 s") {
    const auto t0 = dj::Clock::time_point{} + std::chrono::hours(1);
    dj::Requests requests;
    CHECK(requests.Front() == nullptr);
    requests.Add(At("111", "Ann", t0));
    requests.Add(At("222", "Bob", t0 + std::chrono::seconds(10)));
    REQUIRE(requests.Size() == 2);
    CHECK(requests.Front()->name == "Ann");
    CHECK(requests.Expire(t0 + std::chrono::seconds(29)).empty());
    const auto expired = requests.Expire(t0 + std::chrono::seconds(30));
    REQUIRE(expired.size() == 1);
    CHECK(expired[0].name == "Ann");
    CHECK(requests.Front()->name == "Bob");
    CHECK(requests.Expire(t0 + std::chrono::seconds(40)).size() == 1);
    CHECK(requests.Empty());
}

TEST_CASE("a friend asking again replaces their older request, in its place") {
    const auto t0 = dj::Clock::time_point{} + std::chrono::hours(1);
    dj::Requests requests;
    requests.Add(At("111", "Ann", t0));
    requests.Add(At("222", "Bob", t0 + std::chrono::seconds(1)));
    requests.Add(At("111", "Ann B.", t0 + std::chrono::seconds(20)));
    REQUIRE(requests.Size() == 2);
    CHECK(requests.Front()->user_id == "111");
    CHECK(requests.Front()->name == "Ann B.");
    // the newer one's age: Bob's runs out first now
    const auto expired = requests.Expire(t0 + std::chrono::seconds(31));
    REQUIRE(expired.size() == 1);
    CHECK(expired[0].user_id == "222");
    CHECK(requests.Size() == 1);
}

TEST_CASE("an answered request leaves the queue") {
    const auto t0 = dj::Clock::time_point{} + std::chrono::hours(1);
    dj::Requests requests;
    requests.Add(At("111", "Ann", t0));
    requests.Add(At("222", "Bob", t0));
    const auto bob = requests.Take("222");
    REQUIRE(bob);
    CHECK(bob->name == "Bob");
    CHECK_FALSE(requests.Take("222"));
    CHECK(requests.TakeAll().size() == 1);
    CHECK(requests.Empty());
}

TEST_CASE("a party ID is band3's and the random number's") {
    CHECK(dj::PartyId(0x0123456789abcdefULL) == "band3-0123456789abcdef");
    CHECK(dj::PartyId(1) != dj::PartyId(2));
}

TEST_CASE("Discord's handshake answer names the signed-in account") {
    const auto event = dj::ParseEvent(
        R"({"cmd":"DISPATCH","data":{"v":1,"config":{"cdn_host":"cdn.discordapp.com"},)"
        R"("user":{"id":"100000000000000001","username":"host","discriminator":"0","global_name":"Host"}},)"
        R"("evt":"READY","nonce":null})");
    REQUIRE(event);
    CHECK(event->kind == dj::Event::Kind::kReady);
    CHECK(event->user_id == "100000000000000001");
    CHECK(event->user_name == "Host");
}

TEST_CASE("ACTIVITY_JOIN hands the joiner the host's secret") {
    const auto event = dj::ParseEvent(
        R"({"cmd":"DISPATCH","data":{"secret":"b3j1:203.0.113.5:9103:192.168.1.20"},"evt":"ACTIVITY_JOIN","nonce":null})");
    REQUIRE(event);
    CHECK(event->kind == dj::Event::Kind::kJoin);
    CHECK(event->secret == "b3j1:203.0.113.5:9103:192.168.1.20");
}

TEST_CASE("ACTIVITY_JOIN_REQUEST names who asks, by global name or else username") {
    auto event = dj::ParseEvent(
        R"({"cmd":"DISPATCH","data":{"user":{"id":"100000000000000002","username":"joiner",)"
        R"("discriminator":"0","global_name":"Joiner é","avatar":null}},"evt":"ACTIVITY_JOIN_REQUEST","nonce":null})");
    REQUIRE(event);
    CHECK(event->kind == dj::Event::Kind::kJoinRequest);
    CHECK(event->user_id == "100000000000000002");
    CHECK(event->user_name == "Joiner \xC3\xA9");
    event = dj::ParseEvent(
        R"({"cmd":"DISPATCH","data":{"user":{"id":"7","username":"joiner","global_name":null}},"evt":"ACTIVITY_JOIN_REQUEST"})");
    REQUIRE(event);
    CHECK(event->user_name == "joiner");
    // a user ID that isn't one is left alone
    for (const char* id : {R"("")", R"("12a")", R"(null)", R"("123456789012345678901")"}) {
        INFO(id);
        event = dj::ParseEvent(std::string(R"({"cmd":"DISPATCH","data":{"user":{"id":)") + id +
                               R"(,"username":"x"}},"evt":"ACTIVITY_JOIN_REQUEST"})");
        REQUIRE(event);
        CHECK(event->kind == dj::Event::Kind::kOther);
    }
}

TEST_CASE("an ERROR reply says which command failed, with its code and message") {
    const auto event = dj::ParseEvent(
        R"({"cmd":"SUBSCRIBE","data":{"code":4006,"message":"Not authenticated or invalid scope"},"evt":"ERROR","nonce":"3"})");
    REQUIRE(event);
    CHECK(event->kind == dj::Event::Kind::kError);
    CHECK(event->cmd == "SUBSCRIBE");
    CHECK(event->nonce == "3");
    CHECK(event->error_code == 4006);
    CHECK(event->error_message == "Not authenticated or invalid scope");
}

TEST_CASE("replies to commands are other frames, and only JSON objects are frames") {
    const auto reply = dj::ParseEvent(R"({"cmd":"SUBSCRIBE","data":{"evt":"ACTIVITY_JOIN"},"evt":null,"nonce":"1"})");
    REQUIRE(reply);
    CHECK(reply->kind == dj::Event::Kind::kOther);
    CHECK(reply->cmd == "SUBSCRIBE");
    CHECK(reply->nonce == "1");
    CHECK_FALSE(dj::ParseEvent("not json"));
    CHECK_FALSE(dj::ParseEvent("[1,2]"));
}

TEST_CASE("an activity without a party offers no join") {
    detail::Presence menus;
    const std::string json = detail::ActivityJson(menus, 1234, 7);
    const auto parsed = band3::json::Parse(json);
    REQUIRE(parsed);
    CHECK((*parsed)["cmd"].Text() == "SET_ACTIVITY");
    CHECK((*parsed)["nonce"].Text() == "7");
    const auto& activity = (*parsed)["args"]["activity"];
    CHECK(activity["details"].Text() == "Browsing Songs");
    CHECK(activity["party"].IsNull());
    CHECK(activity["secrets"].IsNull());
    CHECK(activity["instance"].IsNull());
}

TEST_CASE("an activity with a party offers Ask to Join with its secret") {
    detail::Presence menus;
    const dj::Party party{"band3-0123456789abcdef", 2, "b3j1:203.0.113.5:9103:192.168.1.20"};
    const std::string json = detail::ActivityJson(menus, 1234, 8, false, &party);
    const auto parsed = band3::json::Parse(json);
    REQUIRE(parsed);
    CHECK((*parsed)["args"]["pid"].Number() == 1234);
    const auto& activity = (*parsed)["args"]["activity"];
    CHECK(activity["state"].Text() == "In Menus");
    CHECK(activity["party"]["id"].Text() == "band3-0123456789abcdef");
    REQUIRE(activity["party"]["size"].Items().size() == 2);
    CHECK(activity["party"]["size"].Items()[0].Number() == 2);
    CHECK(activity["party"]["size"].Items()[1].Number() == 4);
    CHECK(activity["party"]["privacy"].Number() == 1);
    CHECK(activity["secrets"]["join"].Text() == "b3j1:203.0.113.5:9103:192.168.1.20");
    CHECK(activity["instance"].Bool());
    // the party's size is 1 to 4, whatever was counted
    const dj::Party empty{"p", 0, "s"};
    const auto none = band3::json::Parse(detail::ActivityJson(menus, 1, 1, false, &empty));
    REQUIRE(none);
    CHECK((*none)["args"]["activity"]["party"]["size"].Items()[0].Number() == 1);
    // clearing the presence sends no activity at all
    const auto cleared = band3::json::Parse(detail::ActivityJson(menus, 1, 2, true, &party));
    REQUIRE(cleared);
    CHECK((*cleared)["args"]["activity"].IsNull());
}

TEST_CASE("the join commands name the event or the friend") {
    auto parsed = band3::json::Parse(detail::SubscribeJson("ACTIVITY_JOIN_REQUEST", 3));
    REQUIRE(parsed);
    CHECK((*parsed)["cmd"].Text() == "SUBSCRIBE");
    CHECK((*parsed)["evt"].Text() == "ACTIVITY_JOIN_REQUEST");
    CHECK((*parsed)["nonce"].Text() == "3");
    parsed = band3::json::Parse(detail::InviteJson("100000000000000002", 4));
    REQUIRE(parsed);
    CHECK((*parsed)["cmd"].Text() == "SEND_ACTIVITY_JOIN_INVITE");
    CHECK((*parsed)["args"]["user_id"].Text() == "100000000000000002");
    parsed = band3::json::Parse(detail::CloseRequestJson("100000000000000002", 5));
    REQUIRE(parsed);
    CHECK((*parsed)["cmd"].Text() == "CLOSE_ACTIVITY_REQUEST");
    CHECK((*parsed)["args"]["user_id"].Text() == "100000000000000002");
    CHECK((*parsed)["nonce"].Text() == "5");
}

TEST_CASE("an IPC frame is the opcode and length, little-endian, then the JSON") {
    const std::string frame = detail::Frame(4, "{}");
    REQUIRE(frame.size() == 10);
    CHECK(frame.substr(0, 8) == std::string("\x04\0\0\0\x02\0\0\0", 8));
    CHECK(frame.substr(8) == "{}");
}
