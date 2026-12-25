// Checks what the party pages can ask of band3 (src/Party/party_api.cpp): who
// may do what, the PIN, and that the queue follows the game.

#include <doctest/doctest.h>
#include <string>
#include <vector>
#include "src/Net/json.h"
#include "src/Party/party_api.h"

using namespace band3;
using namespace band3::party_queue;

namespace {

struct Pretend : Party::Control, Autopilot::Game {
    std::vector<uint16_t> pressed;
    std::vector<std::string> banners;
    int tokens = 0, paused = 0, resumed = 0, volume = -1, greens = 0;
    bool Press(int player, uint16_t b) override { return player < 3 && (pressed.push_back(b), true); }
    void Pause() override { paused++; }
    void Resume() override { resumed++; }
    void SetVolume(int p) override { volume = p; }
    void SetMuted(bool) override {}
    bool SetVenue(const std::string& v) override { return v == "Arena"; }
    std::string NewToken() override { return "token" + std::to_string(++tokens); }
    void Announce(const std::string& a, const std::string& b, const std::string& c) override {
        banners.push_back(a + "|" + b + "|" + c);
    }
    Select SelectSong(const std::string&) override { return Select::kHighlighted; }
    bool PressGreen() override { return ++greens; }
};

CatalogSong Make(const std::string& name) {
    CatalogSong s;
    s.song = {name, "The " + name, "Artist", 200000, 0};
    SetParts(s, {{"guitar", 2}, {"bass", 1}, {"drum", 9}, {"vocals", 3}, {"band", 2}}, 2);
    return s;
}

struct Rig {
    Pretend game;
    Party party{game};
    Party::Clock::time_point now{std::chrono::hours(1)};
    GameView view;
    std::string host;
    Rig() {
        party.SetPin("4321");
        party.SetCatalog({Make("one"), Make("two"), Make("three"), Make("four")});
        view.screen = "song_select_screen";
    }
    json::Value Raw(const std::string& body, const std::string& client = "10.0.0.2") {
        const std::string reply = party.Call(body, client, 1000, now);
        auto v = json::Parse(reply);
        REQUIRE_MESSAGE(v, reply);
        return *v;
    }
    std::string Join(const std::string& name) {
        const auto v = Raw("{\"do\":\"join\",\"name\":\"" + name + "\"}");
        CHECK(v["ok"].Bool());
        return v["token"].Text();
    }
    void Login() { host = Raw("{\"do\":\"login\",\"pin\":\"4321\"}")["token"].Text(); }
    json::Value Host(const std::string& what, const std::string& more = "") {
        return Raw("{\"do\":\"host_" + what + "\",\"host\":\"" + host + "\"" + more + "}");
    }
    json::Value Guest(const std::string& me, const std::string& what, const std::string& more = "") {
        return Raw("{\"do\":\"" + what + "\",\"me\":\"" + me + "\"" + more + "}");
    }
    void Tick(int ms = 100) {
        for (int t = 0; t < ms; t += 100) {
            party.Tick(view, game, 1000, now);
            now += std::chrono::milliseconds(100);
        }
    }
    void Play(const std::string& song) {
        view.screen = "game_screen";
        view.in_game = true;
        view.shortname = song;
        Tick();
    }
    void Go(const std::string& screen, bool in_game = false) {
        view.screen = screen;
        view.in_game = in_game;
        if (!in_game) view.shortname.clear();
        Tick();
    }
};

}  // namespace

TEST_CASE("The songs' parts") {
    const CatalogSong s = Make("x");
    CHECK(s.tiers[0] == 2);
    CHECK(s.tiers[2] == 6);  // no more than Impossible
    CHECK(s.tiers[3] == -1);
    CHECK(s.tiers[5] == 3);
    CHECK(s.tiers[6] == -1);  // two vocal parts, no third
    Rig r;
    const auto v = json::Parse(*r.party.CatalogJson());
    REQUIRE(v);
    CHECK((*v)["songs"].Items().size() == 4);
}

TEST_CASE("A guest asks for a song and signs up") {
    Rig r;
    CHECK_FALSE(r.Raw("{\"do\":\"add\",\"song\":\"one\"}")["ok"].Bool());
    const std::string ann = r.Join("Ann"), bo = r.Join("Bo");
    auto v = r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\"]");
    CHECK(v["ok"].Bool());
    const auto& entry = v["state"]["queue"].Items()[0];
    CHECK(entry["by_name"].Text() == "Ann");
    CHECK(entry["slots"].Items()[0]["name"].Text() == "Ann");
    CHECK_FALSE(r.Guest(ann, "add", ",\"song\":\"nope\"")["ok"].Bool());
    const std::string id = ",\"entry\":" + std::to_string(static_cast<int>(entry["id"].Number(0)));
    CHECK_FALSE(r.Guest(bo, "signup", id + ",\"part\":\"guitar\"")["ok"].Bool());
    CHECK(r.Guest(bo, "signup", id + ",\"part\":\"drums\"")["ok"].Bool());
    CHECK_FALSE(r.Guest(bo, "remove", id)["ok"].Bool());
    CHECK(r.Guest(bo, "leave", id + ",\"part\":\"drums\"")["ok"].Bool());
    // joining again is a new name, not a new guest
    CHECK(r.Guest(bo, "join", ",\"name\":\"Bob\"")["state"]["me"]["name"].Text() == "Bob");
    // another's secrets aren't in the state
    const std::string state = r.party.Call("{\"do\":\"state\",\"me\":\"" + bo + "\"}", "", 0, r.now);
    CHECK(state.find(ann) == std::string::npos);
    CHECK(state.find("settings") == std::string::npos);
    CHECK(state.find("4321") == std::string::npos);
}

TEST_CASE("Only the host does the host's things") {
    Rig r;
    const std::string ann = r.Join("Ann");
    for (const char* what : {"set", "clear", "press", "pause", "start", "guest_block", "volume", "announce"}) {
        CHECK_FALSE(r.Guest(ann, std::string("host_") + what, ",\"host\":\"" + ann + "\"")["ok"].Bool());
    }
    CHECK_FALSE(r.Raw("{\"do\":\"host_clear\",\"host\":\"\"}")["ok"].Bool());
    r.Login();
    CHECK(r.party.Settings().lock.lock);  // host mode
    CHECK(r.Host("set", ",\"lock\":false,\"max_requests\":2,\"parts\":[\"guitar\",\"drums\"]")["ok"].Bool());
    CHECK_FALSE(r.party.Settings().lock.lock);
    CHECK(r.party.TheQueue().rules.max_requests == 2);
    CHECK(r.party.TheQueue().rules.parts == (Bit(Part::kGuitar) | Bit(Part::kDrums)));
    CHECK(r.Host("press", ",\"button\":\"green\"")["ok"].Bool());
    CHECK(r.game.pressed.size() == 1);
    CHECK_FALSE(r.Host("press", ",\"button\":\"green\",\"player\":4")["ok"].Bool());
    CHECK_FALSE(r.Host("press", ",\"button\":\"guide\"")["ok"].Bool());
    CHECK(r.Host("volume", ",\"percent\":500")["ok"].Bool());
    CHECK(r.game.volume == 100);
    CHECK_FALSE(r.Host("venue", ",\"venue\":\"Moon\"")["ok"].Bool());
    // a new PIN signs them out
    r.party.SetPin("9");
    CHECK_FALSE(r.Host("clear")["ok"].Bool());
}

TEST_CASE("Guessing the PIN takes a while") {
    Rig r;
    for (int i = 0; i < 5; i++) CHECK_FALSE(r.Raw("{\"do\":\"login\",\"pin\":\"1\"}", "a")["ok"].Bool());
    CHECK_FALSE(r.Raw("{\"do\":\"login\",\"pin\":\"4321\"}", "a")["ok"].Bool());
    CHECK(r.Raw("{\"do\":\"login\",\"pin\":\"4321\"}", "b")["ok"].Bool());
    r.now += std::chrono::seconds(31);
    CHECK(r.Raw("{\"do\":\"login\",\"pin\":\"4321\"}", "a")["ok"].Bool());
    r.party.SetPin("");
    CHECK_FALSE(r.Raw("{\"do\":\"login\",\"pin\":\"\"}", "c")["ok"].Bool());
}

TEST_CASE("The queue follows the game") {
    Rig r;
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\"]")["ok"].Bool());
    CHECK(r.Guest(ann, "add", ",\"song\":\"two\"")["ok"].Bool());
    r.Go("song_select_screen");
    r.Play("two");  // picked by hand
    REQUIRE(r.party.TheQueue().Current());
    CHECK(r.party.TheQueue().Current()->song.shortname == "two");
    CHECK(r.party.TheQueue().Size() == 1);
    r.Go("coop_endgame_screen", true);
    CHECK(r.party.TheQueue().Current());
    CHECK(r.game.banners.back() == "Up next: The one|Artist|Guitar: Ann");
    // a restart from the results is the same song
    r.Play("two");
    CHECK(r.party.TheQueue().Current()->song.shortname == "two");
    r.Go("coop_endgame_screen", true);
    r.Go("song_select_screen");
    CHECK_FALSE(r.party.TheQueue().Current());
    CHECK(r.party.TheQueue().History().size() == 1);
    // a song nobody asked for leaves the queue as it is
    r.Play("four");
    CHECK_FALSE(r.party.TheQueue().Current());
    CHECK(r.party.TheQueue().Size() == 1);
}

TEST_CASE("The host starts the next song, and it can start by itself") {
    Rig r;
    r.Login();
    CHECK_FALSE(r.Host("start")["ok"].Bool());  // nothing to start
    const std::string ann = r.Join("Ann");
    for (const char* s : {"one", "two"}) CHECK(r.Guest(ann, "add", std::string(",\"song\":\"") + s + "\"")["ok"].Bool());
    r.Tick();
    CHECK(r.Host("start")["state"]["pilot"]["busy"].Bool());
    r.Tick(3000);
    CHECK(r.game.greens == 1);
    r.Go("part_difficulty_screen");
    CHECK_FALSE(r.party.ThePilot().Busy());
    r.Play("one");
    CHECK_FALSE(r.Host("start")["ok"].Bool());  // one's playing
    CHECK(r.Host("set", ",\"auto_next\":true,\"auto_delay\":10")["ok"].Bool());
    r.Go("coop_endgame_screen", true);
    r.Tick(5000);
    CHECK_FALSE(r.party.ThePilot().Busy());
    r.Tick(6000);
    CHECK(r.party.ThePilot().Busy());
    // the host's remote takes over
    CHECK(r.Host("press", ",\"button\":\"red\"")["ok"].Bool());
    CHECK_FALSE(r.party.ThePilot().Busy());
    r.Tick(30000);
    CHECK_FALSE(r.party.ThePilot().Busy());
}

TEST_CASE("What the game's own screen shows") {
    Rig r;
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\",\"vocals\"]")["ok"].Bool());
    r.Go("song_select_screen");
    const auto kind = [&] { return r.party.Screen(r.now).kind; };
    CHECK(kind() == ScreenKind::kNone);  // unlocked: the players are choosing
    r.Login();
    CHECK(kind() == ScreenKind::kBoard);
    const ScreenInfo info = r.party.Screen(r.now);
    REQUIRE(info.next.size() == 1);
    CHECK(info.next[0].players.size() == 2);
    CHECK(info.next[0].players[0].part == "Guitar");
    CHECK(info.next[0].free == "bass, drums");
    // out of the host's way
    CHECK(r.Host("press", ",\"button\":\"down\"")["ok"].Bool());
    CHECK(kind() == ScreenKind::kNone);
    r.Tick(13000);
    CHECK(kind() == ScreenKind::kBoard);
    r.Go("");  // between two screens
    CHECK(kind() == ScreenKind::kBoard);
    r.Go("part_difficulty_screen");
    CHECK(kind() == ScreenKind::kNone);
    r.Play("one");
    CHECK(kind() == ScreenKind::kCorner);
    r.Go("coop_endgame_screen", true);
    CHECK(kind() == ScreenKind::kNone);  // the scores first
    r.Tick(13000);
    CHECK(kind() == ScreenKind::kBoard);
    CHECK(r.Host("set", ",\"board\":false,\"spot\":0,\"spot_size\":2")["ok"].Bool());
    CHECK(kind() == ScreenKind::kNone);
    Rig back;
    CHECK(back.party.Load(r.party.Save(), false));
    CHECK_FALSE(back.party.Settings().screen.board);
    CHECK(back.party.Settings().screen.spot == ScreenSpot::kOff);
    CHECK(back.party.Settings().screen.size == 2);
}

TEST_CASE("The song being started taken out of the queue") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick();
    CHECK(r.Host("start")["ok"].Bool());
    CHECK(r.Host("clear")["ok"].Bool());
    r.Tick(5000);
    CHECK(r.game.greens == 0);
}

TEST_CASE("Kept over a restart") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\"]")["ok"].Bool());
    CHECK(r.Host("set", ",\"auto_next\":true,\"menu_player\":2,\"max_requests\":5")["ok"].Bool());
    const std::string saved = r.party.Save();

    Rig back;
    CHECK(back.party.Load(saved, true));
    CHECK(back.party.Save() == saved);
    back.host = r.host;
    CHECK(back.Host("unpin")["ok"].Bool());
    CHECK(back.Guest(ann, "state")["state"]["me"]["name"].Text() == "Ann");
    CHECK(back.party.Settings().lock.lock);

    // another night: the settings, not the guests or the lock
    Rig later;
    CHECK(later.party.Load(saved, false));
    CHECK(later.party.TheQueue().Size() == 0);
    CHECK(later.party.TheQueue().rules.max_requests == 5);
    CHECK(later.party.Settings().auto_next);
    CHECK_FALSE(later.party.Settings().lock.lock);
    CHECK_FALSE(later.party.Load("{}", true));
    CHECK_FALSE(later.party.Load("", true));
}

TEST_CASE("Nonsense is answered, not believed") {
    Rig r;
    CHECK_FALSE(r.Raw("")["ok"].Bool());
    CHECK_FALSE(r.Raw("[]")["ok"].Bool());
    CHECK_FALSE(r.Raw("{\"do\":5}")["state"]["host"].Bool());
    const std::string ann = r.Join("<b>Ann</b>");
    CHECK_FALSE(r.Guest(ann, "signup", ",\"entry\":1e300,\"part\":\"guitar\"")["ok"].Bool());
    CHECK_FALSE(r.Guest(ann, "launch")["ok"].Bool());
}
