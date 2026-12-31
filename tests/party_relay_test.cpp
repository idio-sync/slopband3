// Checks how the party's page is kept on band3's server (src/Party/party_relay.cpp),
// against a pretend server: what's sent and when, and what happens when it's lost.

#include <doctest/doctest.h>
#include <chrono>
#include <string>
#include <vector>
#include "src/Net/json.h"
#include "src/Party/party_relay.h"

using namespace band3;
using namespace band3::party_queue;
using namespace std::chrono_literals;

namespace {

struct Server {
    struct Seen {
        std::string url, what;
        json::Value body;
        std::vector<std::string> headers;
    };
    std::vector<Seen> seen;
    std::string next = R"({"ok":true,"calls":[],"phones":3})";
    std::string open = R"({"ok":true,"songs":"","state":false})";
    int status = 200;
    std::string failing;  // only this one gets `status`

    Relay::Answer Take(const std::string& url, const Relay::Request& r) {
        const std::string what = r.path.substr(r.path.rfind('/') + 1);
        const auto body = json::Parse(r.body);
        REQUIRE_MESSAGE(body, r.body);
        seen.push_back({url, what, *body, r.headers});
        if (status != 200 && (failing.empty() || failing == what)) {
            return {status, status ? R"({"ok":false,"error":"No."})" : "", status ? "" : "no route"};
        }
        return {200, what == "next" ? next : what == "open" ? open : R"({"ok":true})", ""};
    }
    size_t Count(const std::string& what) const {
        size_t n = 0;
        for (const Seen& s : seen) n += s.what == what;
        return n;
    }
    const Seen& Last(const std::string& what) const {
        for (auto it = seen.rbegin(); it != seen.rend(); ++it) {
            if (it->what == what) return *it;
        }
        FAIL("never asked to ", what);
        return seen.front();
    }
    bool Sent(const Seen& s, const std::string& header) const { return std::ranges::find(s.headers, header) != s.headers.end(); }
};

struct Rig {
    Server server;
    Relay::Config config{true, "https://example.com/p", "key"};
    OnlineState state{{"ABCDEFGH", "secret"}, R"({"n":1})", "k1", -1, false, 1, "songs1"};
    std::vector<std::string> called;
    Relay relay{{
        [this](const std::string& url, const Relay::Request& r) { return server.Take(url, r); },
        [this] { return config; },
        [this] { return state; },
        [] { return std::vector<std::pair<std::string, std::string>>{{"tok", R"({"me":{"id":1}})"}}; },
        [] { return std::make_shared<const std::string>(R"({"songs":[]})"); },
        [this](const std::string& body, const std::string& device) {
            called.push_back(device + " " + body);
            state.key += "+";
            return std::string(R"({"ok":true,"token":"new"})");
        },
    }};
    Relay::Clock::time_point now = Relay::Clock::now();
    void Later(std::chrono::milliseconds by) {
        now += by;
        relay.States(now);
    }
};

}  // namespace

TEST_CASE("The party opens online, songs and all") {
    Rig r;
    CHECK_FALSE(r.relay.Status(r.now).connected);
    CHECK(r.relay.Calls() == 0ms);
    REQUIRE(r.server.seen.size() == 3);
    CHECK(r.server.seen[0].url == "https://example.com/p/api/host/open");
    CHECK(r.server.seen[0].body["code"].Text() == "ABCDEFGH");
    CHECK(r.server.seen[0].body["key"].Text() == "key");
    CHECK(r.server.Sent(r.server.seen[0], "Authorization: Bearer secret"));
    CHECK(r.server.seen[1].what == "songs");
    CHECK(r.server.Sent(r.server.seen[1], "X-Songs: songs1"));
    CHECK(r.server.seen[2].what == "state");
    CHECK(r.server.seen[2].body["shared"]["n"].Number(0) == 1);
    CHECK(r.server.seen[2].body["guests"]["tok"]["me"]["id"].Number(0) == 1);
    const OnlineStatus s = r.relay.Status(r.now);
    CHECK(s.connected);
    CHECK(s.url == "https://example.com/p/ABCDEFGH");
    r.relay.Calls();
    CHECK(r.relay.Status(r.now).phones == 3);
}

TEST_CASE("Only changes go to the server") {
    Rig r;
    r.relay.Calls();
    const size_t at = r.server.Count("state");
    for (int i = 0; i < 20; i++) r.Later(1000ms);
    CHECK(r.server.Count("state") == at);
    // the queue changed, the guests didn't
    r.state.key = "k2";
    r.Later(1000ms);
    CHECK(r.server.Count("state") == at + 1);
    CHECK_FALSE(r.server.Last("state").body["shared"].IsNull());
    CHECK(r.server.Last("state").body["guests"].IsNull());
    // and the other way around
    r.state.revision++;
    r.Later(1000ms);
    CHECK(r.server.Last("state").body["shared"].IsNull());
    CHECK_FALSE(r.server.Last("state").body["guests"].IsNull());
    // many at once are one, a second later
    const size_t before = r.server.Count("state");
    for (int i = 0; i < 9; i++) {
        r.state.key += "x";
        r.Later(100ms);
    }
    CHECK(r.server.Count("state") == before);
    r.Later(200ms);
    CHECK(r.server.Count("state") == before + 1);
}

TEST_CASE("A song playing isn't news until it's somewhere else") {
    Rig r;
    r.relay.Calls();
    r.state.key = "playing";
    r.state.position_ms = 0;
    r.state.moving = true;
    r.Later(2000ms);
    const size_t at = r.server.Count("state");
    for (int i = 0; i < 60; i++) {
        r.state.position_ms += 1000;
        r.Later(1000ms);
    }
    CHECK(r.server.Count("state") == at);
    r.state.position_ms += 10000;
    r.Later(1000ms);
    CHECK(r.server.Count("state") == at + 1);
}

TEST_CASE("Guests' calls are answered, and the page is there first") {
    Rig r;
    r.relay.Calls();
    r.server.next = R"({"ok":true,"calls":[{"id":7,"device":"d1","body":"{\"do\":\"join\"}"}],"phones":1})";
    r.server.seen.clear();
    r.relay.Calls();
    REQUIRE(r.called.size() == 1);
    CHECK(r.called[0] == R"(d1 {"do":"join"})");
    CHECK(r.server.seen.back().what == "state");
    r.server.next = R"({"ok":true,"calls":[],"phones":1})";
    r.relay.Calls();
    const auto& answers = r.server.Last("next").body["answers"].Items();
    REQUIRE(answers.size() == 1);
    CHECK(answers[0]["id"].Number(0) == 7);
    CHECK(answers[0]["reply"]["token"].Text() == "new");
    r.relay.Calls();
    CHECK(r.server.Last("next").body["answers"].Items().empty());
}

TEST_CASE("The internet goes, and comes back") {
    Rig r;
    r.relay.Calls();
    r.server.status = 0;
    CHECK(r.relay.Calls() > 0ms);
    const auto now = Relay::Clock::now();
    CHECK(r.relay.Status(now).connected);  // it may be a moment
    CHECK_FALSE(r.relay.Status(now + 31s).connected);
    CHECK(r.relay.Status(now + 31s).problem == "Can't reach the server");
    r.server.status = 200;
    r.relay.Calls();
    CHECK(r.relay.Status(Relay::Clock::now() + 31s).connected);
}

TEST_CASE("The server starts anew") {
    Rig r;
    r.relay.Calls();
    r.server.status = 404;
    r.server.failing = "next";
    CHECK(r.relay.Calls() == 0ms);
    CHECK(r.relay.Status(Relay::Clock::now()).connected);  // no banner for this
    r.server.status = 200;
    r.server.seen.clear();
    r.relay.Calls();
    CHECK(r.server.seen[0].what == "open");
    CHECK(r.server.Count("songs") == 1);
    CHECK_FALSE(r.server.Last("state").body["guests"].IsNull());
    CHECK(r.relay.Status(Relay::Clock::now() + 31s).connected);
}

TEST_CASE("A server that says no") {
    Rig r;
    r.server.status = 403;
    CHECK(r.relay.Calls() > 0ms);
    CHECK_FALSE(r.relay.Status(r.now).connected);
    CHECK(r.relay.Status(r.now).problem == "No.");
    CHECK(r.server.Count("state") == 0);
    // it isn't asked over and over
    for (int i = 0; i < 5; i++) CHECK(r.relay.Calls() > 0ms);
    CHECK(r.server.Count("open") == 1);
    // the right key is tried at once
    r.server.status = 200;
    r.config.key = "another";
    CHECK(r.relay.Calls() == 0ms);
    CHECK(r.relay.Status(r.now).connected);
}

TEST_CASE("Something else to open ends the wait for calls") {
    Rig r;
    r.relay.Calls();
    r.Later(1000ms);
    CHECK(r.server.Count("wake") == 0);
    r.state.room.code = "HJKLMNPQ";
    const size_t states = r.server.Count("state");
    for (int i = 0; i < 3; i++) r.Later(1000ms);
    CHECK(r.server.Count("wake") == 1);
    CHECK(r.server.Sent(r.server.Last("wake"), "X-Party: ABCDEFGH"));
    CHECK(r.server.Count("state") == states);
    r.relay.Calls();
    r.Later(1000ms);
    CHECK(r.server.Count("wake") == 1);
    // and so does turning it off
    r.config.on = false;
    r.Later(1000ms);
    CHECK(r.server.Count("wake") == 2);
}

TEST_CASE("A new code, a new party, and off") {
    Rig r;
    r.relay.Calls();
    r.state.room.code = "HJKLMNPQ";
    r.server.open = R"({"ok":true,"songs":"songs1","state":true})";
    r.server.seen.clear();
    r.relay.Calls();
    CHECK(r.server.seen[0].body["code"].Text() == "HJKLMNPQ");
    CHECK(r.server.seen[0].body["replaces"].Text() == "ABCDEFGH");
    CHECK(r.server.Count("close") == 0);
    CHECK(r.server.Count("songs") == 0);
    CHECK(r.relay.Status(r.now).url == "https://example.com/p/HJKLMNPQ");

    r.state.room = {"QQQQQQQQ", "other"};
    r.server.seen.clear();
    r.relay.Calls();
    CHECK(r.server.seen[0].what == "close");
    CHECK(r.server.Sent(r.server.seen[0], "Authorization: Bearer secret"));
    CHECK(r.server.seen[1].body["replaces"].Text().empty());

    r.config.on = false;
    r.server.seen.clear();
    r.relay.Calls();
    CHECK(r.server.seen.size() == 1);
    CHECK(r.server.seen[0].what == "close");
    CHECK_FALSE(r.relay.Status(r.now).connected);
    r.relay.Calls();
    CHECK(r.server.seen.size() == 1);
    r.config.on = true;
    r.relay.Calls();
    CHECK(r.relay.Status(Relay::Clock::now()).connected);
}

TEST_CASE("Only https, or this PC") {
    CHECK(Relay::Usable("https://rockband.idiosynchronic.com/p"));
    CHECK(Relay::Usable("http://127.0.0.1:19536/p"));
    CHECK_FALSE(Relay::Usable("http://example.com/p"));
    CHECK_FALSE(Relay::Usable("http://127.0.0.1.example.com/p"));
    CHECK_FALSE(Relay::Usable(""));
    Rig r;
    r.config.server = "http://example.com/p";
    r.relay.Calls();
    CHECK(r.server.seen.empty());
}
