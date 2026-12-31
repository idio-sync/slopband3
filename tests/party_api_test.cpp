// Checks what the party pages can ask of band3 (src/Party/party_api.cpp): who
// may do what, the PIN, and that the queue follows the game.

#include <doctest/doctest.h>
#include <algorithm>
#include <format>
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
    std::vector<int> left;
    void Leave(int player) override { left.push_back(player); }
    void Pause() override { paused++; }
    void Resume() override { resumed++; }
    void SetVolume(int p) override { volume = p; }
    void SetMuted(bool) override {}
    bool SetVenue(const std::string& v) override { return v == "Arena"; }
    std::string NewToken() override { return std::format("{:08x}{:024x}", ++tokens * 0x9E3779B1u, 0); }
    void Announce(const std::string& a, const std::string& b, const std::string& c) override {
        banners.push_back(a + "|" + b + "|" + c);
    }
    int online = -1;
    void SetOnline(bool on) override { online = on; }
    std::string broken;  // a song the game's list doesn't have
    int tried_broken = 0;
    Select SelectSong(const std::string& name) override {
        return name == broken ? tried_broken++, Select::kUnknownSong : Select::kHighlighted;
    }
    int opened = 0;
    void OpenLibrary() override { opened++; }
    bool controller = true;
    bool PressGreen() override { return controller && ++greens; }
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
    int phones = 0;
    std::string Join(const std::string& name) {
        const auto v = Raw("{\"do\":\"join\",\"name\":\"" + name + "\"}", "10.0.1." + std::to_string(++phones));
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

TEST_CASE("The first song starts by itself from the song list") {
    Rig r;
    r.Login();
    r.Tick(60000);
    CHECK(r.game.greens == 0);  // nothing asked for
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    // time for others to sign up, from when it was asked for
    r.Tick(19000);
    CHECK_FALSE(r.party.ThePilot().Busy());
    r.Tick(5000);
    CHECK(r.game.greens == 1);
    r.Go("part_difficulty_screen");
    r.Tick(60000);
    CHECK(r.game.greens == 1);  // the players are choosing
    r.Play("one");
    REQUIRE(r.party.TheQueue().Current());
    CHECK(r.party.TheQueue().Current()->song.shortname == "one");
}

TEST_CASE("A song starts by itself only between songs, and only when it's on") {
    Rig r;
    r.Login();
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Go("main_hub_screen");
    r.Tick(60000);
    CHECK(r.game.greens == 0);
    CHECK(r.game.opened == 0);
    CHECK_FALSE(r.party.ThePilot().Failed());
    CHECK(r.Host("set", ",\"auto_next\":false")["ok"].Bool());
    r.Go("song_select_screen");
    r.Tick(60000);
    CHECK(r.game.greens == 0);
    // the remote on the way there doesn't call it off
    r.Go("main_hub_screen");
    CHECK(r.Host("set", ",\"auto_next\":true")["ok"].Bool());
    CHECK(r.Host("press", ",\"button\":\"green\"")["ok"].Bool());
    r.Tick();
    r.Go("song_select_screen");
    r.Tick(24000);
    CHECK(r.game.greens == 1);
}

TEST_CASE("An automatic start that fails is tried again") {
    Rig r;
    r.Login();
    r.game.controller = false;
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick(24000);
    CHECK(r.party.ThePilot().Failed());
    r.game.controller = true;
    r.Tick(24000);
    CHECK(r.game.greens == 1);
}

TEST_CASE("What the game's own screen shows") {
    Rig r;
    r.Login();
    r.Go("song_select_screen");
    const auto kind = [&] { return r.party.Screen(r.now).kind; };
    CHECK(kind() == ScreenKind::kNone);  // nobody's using the queue
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\",\"vocals\"]")["ok"].Bool());
    r.Tick();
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
    CHECK(r.Guest(ann, "add", ",\"song\":\"two\"")["ok"].Bool());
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
    CHECK(r.Host("set", ",\"auto_next\":false,\"menu_player\":2,\"max_requests\":5")["ok"].Bool());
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
    CHECK_FALSE(later.party.Settings().auto_next);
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

TEST_CASE("What a guest plays on goes with their sign-up") {
    Rig r;
    const std::string ann = r.Join("Ann");
    auto v = r.Guest(ann, "add", R"(,"song":"one","parts":["guitar"],"difficulty":{"guitar":"hard"})");
    REQUIRE(v["ok"].Bool());
    CHECK(v["state"]["queue"].Items()[0]["slots"].Items()[0]["difficulty"].Text() == "hard");
    CHECK(v["state"]["me"]["difficulty"]["guitar"].Text() == "hard");
    // remembered for the next song, and not for another instrument
    v = r.Guest(ann, "add", R"(,"song":"two","parts":["guitar"])");
    CHECK(v["state"]["queue"].Items()[1]["slots"].Items()[0]["difficulty"].Text() == "hard");
    v = r.Guest(ann, "add", R"(,"song":"three","parts":["drums"],"difficulty":{"drums":"brutal"})");
    CHECK(v["ok"].Bool());
    CHECK(v["state"]["queue"].Items()[2]["slots"].Items()[2]["difficulty"].IsNull());
    // signing up again changes it on that song
    const std::string id = ",\"entry\":" + std::to_string(static_cast<int>(v["state"]["queue"].Items()[0]["id"].Number(0)));
    v = r.Guest(ann, "signup", id + R"(,"part":"guitar","difficulty":{"guitar":"expert"})");
    CHECK(v["state"]["queue"].Items()[0]["slots"].Items()[0]["difficulty"].Text() == "expert");
    CHECK(v["state"]["queue"].Items()[1]["slots"].Items()[0]["difficulty"].Text() == "hard");
    // and it's kept between runs
    Rig again;
    REQUIRE(again.party.Load(r.party.Save(), true));
    v = again.Guest(ann, "state");
    CHECK(v["state"]["queue"].Items()[0]["slots"].Items()[0]["difficulty"].Text() == "expert");
    CHECK(v["state"]["me"]["difficulty"]["guitar"].Text() == "expert");
}

TEST_CASE("The host's No Fail and joining settings are kept") {
    Rig r;
    r.Login();
    auto s = r.Host("logout")["state"];
    CHECK(r.party.Settings().no_fail);
    r.Login();
    s = r.Host("set", R"(,"no_fail":false,"players_join":false,"keep_playing":false)")["state"]["settings"];
    CHECK_FALSE(s["no_fail"].Bool(true));
    CHECK_FALSE(s["players_join"].Bool(true));
    Rig again;
    REQUIRE(again.party.Load(r.party.Save(), true));
    CHECK_FALSE(again.party.Settings().no_fail);
    CHECK_FALSE(again.party.Settings().lock.players_join);
    CHECK_FALSE(again.party.Settings().keep_playing);
}

TEST_CASE("The host puts players in the band and takes them out") {
    Rig r;
    r.Login();
    r.view.band[0].place = {true, true, false, false};
    r.view.band[1].place = {true, false, false, false};
    r.Tick();
    // never the last one: the menus need someone
    CHECK_FALSE(r.Host("player_leave", ",\"player\":1")["ok"].Bool());
    CHECK_FALSE(r.Host("player_leave", ",\"player\":2")["ok"].Bool());
    CHECK_FALSE(r.Host("player_leave", ",\"player\":9")["ok"].Bool());
    CHECK(r.Host("player_join", ",\"player\":2")["ok"].Bool());
    REQUIRE_FALSE(r.game.pressed.empty());
    CHECK(r.game.pressed.back() == *RemoteButton("start"));
    r.view.band[1].place.joined = true;
    r.Tick();
    CHECK_FALSE(r.Host("player_join", ",\"player\":2")["ok"].Bool());
    CHECK(r.Host("player_leave", ",\"player\":2")["ok"].Bool());
    CHECK(r.game.left == std::vector<int>{2});
    CHECK(r.Host("nothing")["state"]["band"].Items()[1]["joined"].Bool());
}

TEST_CASE("The menus are the players' until a song is queued") {
    Rig r;
    const auto kind = [&] { return r.party.Screen(r.now).kind; };
    const std::string ann = r.Join("Ann");
    r.Login();
    CHECK(r.party.Settings().lock.lock);
    for (const char* screen : {"main_hub_screen", "song_select_screen", "part_difficulty_screen"}) {
        r.Go(screen);
        CHECK_FALSE(r.party.Lock(r.now).lock);
        CHECK(kind() != ScreenKind::kBoard);
    }
    // a song someone picked themselves is theirs, to its results and out of them
    r.Play("three");
    CHECK_FALSE(r.party.Lock(r.now).lock);
    r.Go("coop_endgame_screen", true);
    r.Tick(13000);
    CHECK_FALSE(r.party.Lock(r.now).lock);
    CHECK(kind() == ScreenKind::kNone);
    r.Go("song_select_screen");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick();
    CHECK(kind() == ScreenKind::kBoard);
    CHECK(r.party.Lock(r.now).lock);
    CHECK(r.party.Lock(r.now).queue_screen);
    // the last song of the queue: locked while it plays, then the menus are back
    r.Play("one");
    CHECK(r.party.Lock(r.now).lock);
    CHECK_FALSE(r.party.Lock(r.now).queue_screen);
    r.Go("coop_endgame_screen", true);
    CHECK_FALSE(r.party.Lock(r.now).lock);
    r.Go("song_select_screen");
    CHECK_FALSE(r.party.Lock(r.now).lock);
    CHECK(kind() == ScreenKind::kNone);
}

TEST_CASE("The queue screen locks the menus with the host's lock off, and while the host uses the remote") {
    Rig r;
    r.Login();
    CHECK(r.Host("set", ",\"lock\":false")["ok"].Bool());
    r.Go("song_select_screen");
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick();
    CHECK_FALSE(r.party.Settings().lock.lock);  // the host's own switch is as it was
    CHECK(r.party.Lock(r.now).lock);
    CHECK(r.Host("press", ",\"button\":\"down\"")["ok"].Bool());
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kNone);
    CHECK(r.party.Lock(r.now).lock);
    CHECK(r.Host("clear")["ok"].Bool());
    CHECK_FALSE(r.party.Lock(r.now).lock);
}

TEST_CASE("The host takes the queue screen down and puts it up") {
    Rig r;
    const auto kind = [&] { return r.party.Screen(r.now).kind; };
    r.Login();
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\"")["ok"].Bool());
    CHECK_FALSE(r.Guest(ann, "host_queue_screen", ",\"on\":false")["ok"].Bool());
    r.Tick(15000);
    auto s = r.Host("queue_screen", ",\"on\":false")["state"];
    CHECK_FALSE(s["queue_screen"].Bool(true));
    CHECK_FALSE(s["locked"].Bool(true));
    CHECK(kind() == ScreenKind::kNone);
    CHECK_FALSE(r.party.Lock(r.now).lock);
    // it stays down, and no song starts under whoever is in the menus
    r.Tick(60000);
    CHECK(r.Guest(ann, "add", ",\"song\":\"two\"")["ok"].Bool());
    CHECK(kind() == ScreenKind::kNone);
    CHECK(r.game.greens == 0);
    // back up, the wait is a whole one again
    s = r.Host("queue_screen", ",\"on\":true")["state"];
    CHECK(s["queue_screen"].Bool());
    CHECK(s["locked"].Bool());
    CHECK(kind() == ScreenKind::kBoard);
    r.Tick(19000);
    CHECK(r.game.greens == 0);
    r.Tick(5000);
    CHECK(r.game.greens == 1);
    // only until a song plays
    CHECK(r.Host("queue_screen", ",\"on\":false")["ok"].Bool());
    r.Play("three");
    CHECK_FALSE(r.Host("queue_screen", ",\"on\":true")["ok"].Bool());  // not over a song
    r.Go("song_select_screen");
    CHECK(kind() == ScreenKind::kBoard);
    // up with nothing queued, too, or with the setting off
    CHECK(r.Host("clear")["ok"].Bool());
    CHECK(kind() == ScreenKind::kNone);
    CHECK(r.Host("set", ",\"board\":false")["ok"].Bool());
    CHECK(r.Host("queue_screen", ",\"on\":true")["ok"].Bool());
    CHECK(kind() == ScreenKind::kBoard);
    CHECK(r.party.Lock(r.now).lock);
    // nowhere but the song list and the results
    r.Go("main_hub_screen");
    CHECK(kind() != ScreenKind::kBoard);
    CHECK_FALSE(r.Host("queue_screen", ",\"on\":true")["ok"].Bool());
}

TEST_CASE("A song waits for the menu of the player who'd start it") {
    Rig r;
    r.Login();
    r.view.band[0].place = {true, true, false, false, true};
    r.view.band[0].slot = 2;
    r.view.band[0].panel_top = 446;
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick(60000);
    CHECK(r.game.greens == 0);
    CHECK(r.party.Screen(r.now).waiting_for == "Player 1");
    CHECK(r.party.Screen(r.now).panel_tops == std::array<int, 4>{0, 0, 446, 0});
    CHECK_FALSE(r.Host("start")["ok"].Bool());
    // another player in the band can start it
    r.view.band[1].place = {true, true, false, false, false};
    r.Tick(3000);
    CHECK(r.game.greens == 1);
    CHECK(r.party.Screen(r.now).waiting_for.empty());
}

TEST_CASE("The board says when the songs start") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    r.Guest(ann, "add", ",\"song\":\"one\"");
    r.Guest(ann, "add", ",\"song\":\"two\"");
    r.Guest(ann, "add", ",\"song\":\"three\"");
    r.Tick(5000);
    ScreenInfo info = r.party.Screen(r.now);
    REQUIRE(info.starts_s);
    CHECK(*info.starts_s >= 15);
    CHECK(*info.starts_s <= 16);
    // each song before it (200 s), and the minute between two
    REQUIRE(info.next.size() == 3);
    CHECK(info.next[0].shortname == "one");
    CHECK(info.next[1].wait_s == *info.starts_s + 260);
    CHECK(info.next[2].wait_s == *info.starts_s + 520);
    r.Tick(15500);
    info = r.party.Screen(r.now);
    REQUIRE(info.starts_s);
    CHECK(*info.starts_s == 0);
    // nothing starts by itself: no time to give
    Rig off;
    off.Login();
    off.Host("set", ",\"auto_next\":false");
    off.Guest(off.Join("Bo"), "add", ",\"song\":\"one\"");
    off.Tick();
    CHECK_FALSE(off.party.Screen(off.now).starts_s);
}

TEST_CASE("The band has the names of the guests on the song") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann"), bo = r.Join("Bo");
    r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\"]");
    r.Guest(bo, "add", ",\"song\":\"two\",\"parts\":[\"vocals\"]");
    const auto entry = [&](size_t i) {
        return std::to_string(int(r.Raw("{\"do\":\"state\"}")["state"]["queue"].Items()[i]["id"].Number()));
    };
    const std::string two = entry(1);
    r.Guest(ann, "signup", ",\"entry\":" + two + ",\"part\":\"harm2\"");
    r.Tick();
    // nobody's on a song that's only waiting
    CHECK(r.party.Names() == BandNames{});
    r.Host("start", ",\"entry\":" + two);
    r.Go("part_difficulty_screen");
    CHECK(r.party.Names() == BandNames{"", "", "", "", "Bo, Ann"});
    // backed out of
    r.Go("song_select_screen");
    r.Host("stop");
    CHECK(r.party.Names() == BandNames{});
    // picked by hand, from the song's start to the end of its results
    r.Play("one");
    CHECK(r.party.Names() == BandNames{"Ann", "", "", "", ""});
    r.Go("coop_endgame_screen");
    CHECK(r.party.Names() == BandNames{"Ann", "", "", "", ""});
    r.Go("song_select_screen");
    CHECK(r.party.Names() == BandNames{});
}

TEST_CASE("The players of a song started from the queue get what they signed up for") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    r.Guest(ann, "add", R"(,"song":"one","parts":["guitar"],"difficulty":{"guitar":"hard"})");
    r.view.band[0].place.known = r.view.band[0].place.joined = true;
    r.view.band[0].controller = 1;
    r.Tick();
    CHECK(r.party.Picks() == BandPicks{});
    const int starts = r.party.Starts();
    r.Host("start", ",\"entry\":0");
    CHECK(r.party.Starts() == starts + 1);
    CHECK(r.party.Picks() == BandPicks{});
    r.Go("part_difficulty_screen");
    CHECK(r.party.Picks()[0] == BandPick{Part::kGuitar, false, 2});
    r.Play("one");
    CHECK(r.party.Picks() == BandPicks{});
}

TEST_CASE("A song started from the queue says who sings it, before its parts are chosen") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    r.Guest(ann, "add", R"(,"song":"one","parts":["vocals"],"difficulty":{"vocals":"hard"})");
    r.Tick();
    CHECK_FALSE(r.party.Singer());
    r.Host("start", ",\"entry\":0");
    CHECK(r.party.Singer() == 2);
    r.Go("part_difficulty_screen");
    CHECK(r.party.Singer() == 2);
    r.Play("one");
    CHECK_FALSE(r.party.Singer());
}

TEST_CASE("The next players are told as a song ends") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    r.Guest(ann, "add", R"(,"song":"two","parts":["guitar"],"difficulty":{"guitar":"easy"})");
    r.view.length_ms = 200000;
    // loading, with the clock where the song's preview got to
    r.view.position_ms = 190000;
    r.Play("one");
    CHECK_FALSE(r.party.Screen(r.now).soon);
    CHECK(r.Guest(ann, "state")["state"]["up"].Number(-1) == 0);
    CHECK(r.Guest(ann, "state")["state"]["game"]["position_ms"].Number(0) == -1);
    r.view.position_ms = 0;
    r.Tick();
    r.view.position_ms = 100000;
    r.Tick();
    CHECK_FALSE(r.party.Screen(r.now).soon);
    CHECK(r.Guest(ann, "state")["state"]["up"].Number(-1) == 0);
    r.view.position_ms = 139000;
    r.Tick();
    CHECK_FALSE(r.party.Screen(r.now).soon);
    r.view.position_ms = 141000;  // the last minute
    r.Tick();
    const ScreenInfo info = r.party.Screen(r.now);
    CHECK(info.soon);
    REQUIRE(info.next.size() == 1);
    REQUIRE(info.next[0].players.size() == 1);
    CHECK(info.next[0].players[0].difficulty == "Easy");
    // their phone says so, through the results, until they're playing
    CHECK(r.Guest(ann, "state")["state"]["up"].Number(0) > 0);
    r.view.position_ms = 200000;
    r.Go("coop_endgame_screen", true);
    CHECK(r.Guest(ann, "state")["state"]["up"].Number(0) > 0);
    r.view.position_ms = 0;
    r.Play("two");
    CHECK(r.Guest(ann, "state")["state"]["up"].Number(-1) == 0);
}

TEST_CASE("Without a host, guests fill the queue and the game stays the players'") {
    Rig r;
    r.view.url = "http://10.0.0.1:21070/";
    r.Tick();
    CHECK_FALSE(r.Raw("{\"do\":\"state\"}")["state"]["host_in"].Bool(true));
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    REQUIRE(r.game.banners.size() == 1);  // someone at the TV can do something about it
    CHECK(r.game.banners[0].starts_with("A guest asked for a song|"));
    CHECK(r.game.banners[0].find("4321") == std::string::npos);
    CHECK(r.game.banners[0].find("open 10.0.0.1:21070/host|") != std::string::npos);
    CHECK(r.Guest(r.Join("Bo"), "add", ",\"song\":\"two\"")["ok"].Bool());
    CHECK(r.game.banners.size() == 1);  // said once
    r.Tick(60000);
    CHECK(r.game.greens == 0);
    CHECK_FALSE(r.party.Lock(r.now).lock);
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kNone);
    CHECK_FALSE(r.party.QueuedSong());
    // the host arrives: the queue has the game, after the usual wait
    r.Login();
    r.Tick();
    CHECK(r.Raw("{\"do\":\"state\"}")["state"]["host_in"].Bool());
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kBoard);
    CHECK(r.party.Lock(r.now).lock);
    CHECK(r.game.greens == 0);
    r.Tick(24000);
    CHECK(r.game.greens == 1);
}

TEST_CASE("The queue screen comes up once nobody is pressing anything") {
    Rig r;
    r.Login();
    r.view.idle_s = 0.2;
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick(30000);
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kNone);
    CHECK_FALSE(r.party.Lock(r.now).lock);
    CHECK(r.game.greens == 0);
    r.view.idle_s = 3.5;
    r.Tick();
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kBoard);
    CHECK(r.party.Lock(r.now).lock);
    // it stays up when they press on, which does nothing now
    r.view.idle_s = 0;
    r.Tick(1000);
    CHECK(r.party.Screen(r.now).kind == ScreenKind::kBoard);
}

TEST_CASE("A song that can't start is skipped after two tries, and the next one plays") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\"")["ok"].Bool());
    CHECK(r.Guest(ann, "add", ",\"song\":\"two\"")["ok"].Bool());
    r.game.broken = "one";
    for (int s = 0; s < 90 && !r.game.greens; s++) r.Tick(1000);
    auto queue = r.Raw("{\"do\":\"state\"}")["state"]["queue"].Items();
    REQUIRE(queue.size() == 2);
    CHECK(queue[0]["title"].Text() == "The two");
    CHECK(queue[1]["title"].Text() == "The one");
    CHECK_FALSE(queue[1]["aside"].Text().empty());
    CHECK(r.game.tried_broken == 2);
    CHECK(std::ranges::any_of(r.game.banners, [](const std::string& b) { return b.starts_with("Skipped The one|"); }));
    CHECK(r.game.greens == 1);
    // the skipped one isn't on the TV as if it were coming
    r.Play("two");
    CHECK(r.party.Screen(r.now).next.empty());
    r.Go("song_select_screen");
    r.Tick(60000);
    CHECK(r.game.tried_broken == 2);
    CHECK_FALSE(r.Host("start")["ok"].Bool());
    // put back, it's tried again
    r.game.broken.clear();
    CHECK(r.Host("put_back", ",\"entry\":" + std::to_string(int(queue[1]["id"].Number())))["ok"].Bool());
    r.Tick(24000);
    CHECK(r.game.greens == 2);
}

TEST_CASE("A song backed out of waits for the host") {
    Rig r;
    r.Login();
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Tick(24000);
    CHECK(r.game.greens == 1);
    r.Go("part_difficulty_screen");
    r.Go("");  // between two screens
    r.Go("song_select_screen");
    r.Tick(120000);
    CHECK(r.game.greens == 1);
    CHECK(r.party.Screen(r.now).held);
    CHECK(r.Host("unpin")["state"]["held"].Bool());
    CHECK(r.Host("start")["ok"].Bool());
    CHECK_FALSE(r.party.Screen(r.now).held);
    r.Tick(3000);
    CHECK(r.game.greens == 2);
    // a song played ends it: the one after starts by itself again
    r.Play("one");
    CHECK(r.Guest(r.Join("Bo"), "add", ",\"song\":\"two\"")["ok"].Bool());
    r.Go("song_select_screen");
    r.Tick(24000);
    CHECK(r.game.greens == 3);
}

TEST_CASE("Whoever holds up the parts screen is warned, then taken out of the band") {
    Rig r;
    r.Login();
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    for (const size_t i : {size_t(0), size_t(1)}) r.view.band[i].place = {true, true, false, false};
    r.Tick(24000);
    r.Go("part_difficulty_screen");
    const auto warnings = [&] {
        return std::ranges::count_if(r.game.banners, [](const std::string& b) { return b.starts_with("Player 2: choose a part|"); });
    };
    // nobody is ready: nobody is waiting
    r.Tick(60000);
    CHECK(r.game.left.empty());
    CHECK(warnings() == 0);
    r.Go("song_select_screen");
    CHECK(r.Host("start")["ok"].Bool());
    r.Tick(3000);
    r.Go("part_difficulty_screen");
    r.view.band[0].ready = true;
    r.Tick(19000);
    CHECK(warnings() == 0);
    r.Tick(2000);
    CHECK(warnings() == 1);
    CHECK(r.game.left.empty());
    r.Tick(10000);
    CHECK(r.game.left == std::vector<int>{2});
    r.Tick(60000);
    CHECK(r.game.left.size() == 1);
    CHECK(warnings() == 1);
}

TEST_CASE("Nobody still choosing is taken out, nor anyone with it off") {
    for (const bool off : {false, true}) {
        Rig r;
        r.Login();
        if (off) CHECK(r.Host("set", ",\"drop_idle\":0")["state"]["settings"]["drop_idle"].Number(-1) == 0);
        CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
        for (const size_t i : {size_t(0), size_t(1)}) r.view.band[i].place = {true, true, false, false};
        r.view.band[0].ready = true;
        r.view.band[1].idle_s = off ? 1e9 : 2;
        r.Tick(24000);
        r.Go("part_difficulty_screen");
        r.Tick(120000);
        CHECK(r.game.left.empty());
    }
}

TEST_CASE("No Fail is for the queue's songs") {
    Rig r;
    r.Login();
    CHECK_FALSE(r.party.QueuedSong());
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    r.Play("three");  // someone's own
    CHECK_FALSE(r.party.QueuedSong());
    r.Go("song_select_screen");
    CHECK(r.Host("start")["ok"].Bool());
    CHECK(r.party.QueuedSong());
    r.Tick(3000);
    r.Go("part_difficulty_screen");
    CHECK(r.party.QueuedSong());
    r.Play("one");
    CHECK(r.party.QueuedSong());
    r.Go("coop_endgame_screen", true);
    r.Go("song_select_screen");
    CHECK_FALSE(r.party.QueuedSong());
}

TEST_CASE("Hosts are signed out by a new party, and by another night") {
    Rig r;
    r.Login();
    const std::string first = r.host;
    r.Login();
    CHECK(r.Host("unpin")["state"]["hosts"].Number() == 2);
    CHECK(r.Host("new_party")["state"]["hosts"].Number() == 1);
    CHECK_FALSE(r.Raw("{\"do\":\"host_unpin\",\"host\":\"" + first + "\"}")["ok"].Bool());
    CHECK(r.Host("unpin")["ok"].Bool());
    // the same without ending the party
    const std::string kept = r.host;
    r.Login();
    const std::string helper = r.host;
    r.host = kept;
    CHECK(r.Guest(r.Join("Ann"), "add", ",\"song\":\"one\"")["ok"].Bool());
    CHECK(r.Host("sign_out_others")["ok"].Bool());
    CHECK_FALSE(r.Raw("{\"do\":\"host_unpin\",\"host\":\"" + helper + "\"}")["ok"].Bool());
    CHECK(r.party.TheQueue().Size() == 1);
    Rig later;
    CHECK(later.party.Load(r.party.Save(), false));
    later.host = r.host;
    CHECK_FALSE(later.Host("unpin")["ok"].Bool());
}

TEST_CASE("The host lets a guest back in on another phone") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    const auto other = [&] { return r.Raw("{\"do\":\"join\",\"name\":\"Ann\"}", "10.0.9.9"); };
    const auto refused = other();
    CHECK_FALSE(refused["ok"].Bool());
    CHECK(refused["error"].Text().find("let you back in") != std::string::npos);
    const std::string id = std::to_string(r.party.TheQueue().ByToken(ann)->id);
    CHECK_FALSE(r.Guest(ann, "host_guest_release", ",\"guest\":" + id)["ok"].Bool());
    CHECK(r.Host("guest_release", ",\"guest\":" + id)["ok"].Bool());
    const auto back = other();
    CHECK(back["ok"].Bool());
    CHECK(std::to_string(int(back["state"]["me"]["id"].Number())) == id);
}

TEST_CASE("The corner doesn't call the song that's starting the next one") {
    Rig r;
    r.Login();
    const std::string ann = r.Join("Ann");
    CHECK(r.Guest(ann, "add", ",\"song\":\"one\"")["ok"].Bool());
    CHECK(r.Guest(ann, "add", ",\"song\":\"two\"")["ok"].Bool());
    r.Tick(24000);
    r.Go("part_difficulty_screen");
    r.Go("game_screen");  // before the game says which song
    const ScreenInfo info = r.party.Screen(r.now);
    REQUIRE(info.kind == ScreenKind::kCorner);
    REQUIRE(info.next.size() == 1);
    CHECK(info.next[0].shortname == "two");
}

TEST_CASE("A phone online is only ever a guest") {
    Rig r;
    r.Login();
    const auto online = [&](const std::string& body, const std::string& device = "d1") {
        const auto v = json::Parse(r.party.Call(body, device, 1000, r.now, true));
        REQUIRE(v);
        CHECK((*v)["state"].IsNull());
        return *v;
    };
    CHECK_FALSE(online(R"({"do":"login","pin":"4321"})")["ok"].Bool(true));
    CHECK_FALSE(online("{\"do\":\"host_start\",\"host\":\"" + r.host + "\"}")["ok"].Bool(true));
    CHECK_FALSE(online("{\"do\":\"host_online\",\"on\":true,\"host\":\"" + r.host + "\"}")["ok"].Bool(true));
    CHECK(r.game.online == -1);
    const std::string ann = online(R"({"do":"join","name":"Ann"})")["token"].Text();
    CHECK_FALSE(ann.empty());
    CHECK(online("{\"do\":\"add\",\"me\":\"" + ann + "\",\"song\":\"one\"}")["ok"].Bool());
    // blocked, their phone can't come back under another name, but the one beside it can
    const auto guests = r.Host("start_nothing")["state"]["guests"].Items();
    REQUIRE(guests.size() == 1);
    CHECK(guests[0]["online"].Bool());
    r.Host("guest_block", ",\"on\":true,\"guest\":" + guests[0]["id"].Text());
    CHECK_FALSE(online(R"({"do":"join","name":"Anna"})")["ok"].Bool(true));
    CHECK(online(R"({"do":"join","name":"Bo"})", "d2")["ok"].Bool());
}

TEST_CASE("Someone new online waits for the host, when the host says so") {
    Rig r;
    r.Login();
    r.Host("set", ",\"approve\":true");
    const auto online = [&](const std::string& body) { return *json::Parse(r.party.Call(body, "d1", 1000, r.now, true)); };
    const std::string ann = online(R"({"do":"join","name":"Ann"})")["token"].Text();
    const std::string add = "{\"do\":\"add\",\"me\":\"" + ann + "\",\"song\":\"one\"}";
    CHECK(online(add)["error"].Text() == "The host has to let you in first");
    CHECK(r.party.OnlineGuests()[0].second.find("\"waiting\":true") != std::string::npos);
    const std::string bo = r.Join("Bo");  // on the Wi-Fi, as ever
    CHECK(r.Guest(bo, "add", ",\"song\":\"two\"")["ok"].Bool());
    // kept over a restart
    Rig again;
    REQUIRE(again.party.Load(r.party.Save(), true));
    CHECK(again.party.TheQueue().rules.approve);
    CHECK(again.party.TheQueue().Guests()[0].waiting);
    r.Host("guest_accept", ",\"guest\":1");
    CHECK(online(add)["ok"].Bool());
}

TEST_CASE("What goes online") {
    Rig r;
    r.view.url = "http://10.0.0.1:21070/";
    r.Tick();
    const OnlineState at = r.party.Online();
    CHECK(at.room.code.size() == 8);
    CHECK(at.room.code.find_first_not_of("ABCDEFGHJKLMNPQRSTUVWXYZ23456789") == std::string::npos);
    CHECK_FALSE(at.room.secret.empty());
    CHECK(at.room == r.party.Online().room);
    CHECK(at.songs.size() == 16);
    r.party.SetCatalog({Make("one"), Make("two"), Make("three"), Make("four")});
    CHECK(r.party.Online().songs == at.songs);
    r.party.SetCatalog({Make("one")});
    CHECK(r.party.Online().songs != at.songs);
    r.party.SetCatalog({Make("one"), Make("two"), Make("three"), Make("four")});

    const std::string ann = r.Join("Ann"), bo = r.Join("Bo");
    r.Guest(ann, "add", ",\"song\":\"one\",\"parts\":[\"guitar\"]");
    const OnlineState with = r.party.Online();
    CHECK(with.key != at.key);
    CHECK(with.revision != at.revision);
    const auto shared = json::Parse(with.shared);
    REQUIRE(shared);
    CHECK((*shared)["queue"].Items().size() == 1);
    CHECK((*shared)["local"].Text() == "http://10.0.0.1:21070/");
    // nobody's secrets, nor the host's things
    for (const std::string& secret : {ann, bo, with.room.secret, std::string("4321"), std::string("settings"), std::string("controllers")}) {
        CHECK(with.shared.find(secret) == std::string::npos);
    }
    const auto guests = r.party.OnlineGuests();
    REQUIRE(guests.size() == 2);
    CHECK(guests[0].first == ann);
    CHECK((*json::Parse(guests[0].second))["me"]["name"].Text() == "Ann");

    // how far the song is isn't news; pausing it is
    r.view.length_ms = 200000;
    r.view.position_ms = 1000;
    r.Play("two");
    const OnlineState playing = r.party.Online();
    CHECK(playing.moving);
    CHECK(playing.position_ms == 1000);
    r.view.position_ms = 5000;
    r.view.score = 9999;
    r.Tick();
    CHECK(r.party.Online().key == playing.key);
    CHECK(r.party.Online().shared != playing.shared);
    r.view.paused = true;
    r.Tick();
    CHECK(r.party.Online().key != playing.key);
}

TEST_CASE("The page's address online") {
    Rig r;
    r.view.url = "http://10.0.0.1:21070/";
    r.Login();
    const OnlineRoom room = r.party.Online().room;
    r.party.SetOnlineStatus({true, true, 4, "https://example.com/p/" + room.code, ""});
    auto v = r.Host("set")["state"];
    CHECK(v["game"]["url"].Text() == "https://example.com/p/" + room.code);
    CHECK(v["online"]["connected"].Bool());
    CHECK(v["online"]["phones"].Number(0) == 4);
    // back to the one here when it's lost
    r.party.SetOnlineStatus({true, false, 0, "https://example.com/p/" + room.code, "Can't reach the server"});
    r.Tick();
    CHECK(r.Host("set")["state"]["game"]["url"].Text() == "http://10.0.0.1:21070/");
    // a new code is the same party; a new party is another
    r.Host("new_code");
    CHECK(r.party.Online().room.code != room.code);
    CHECK(r.party.Online().room.secret == room.secret);
    Rig again;
    REQUIRE(again.party.Load(r.party.Save(), true));
    CHECK(again.party.Online().room == r.party.Online().room);
    REQUIRE(again.party.Load(r.party.Save(), false));
    CHECK(again.party.Online().room.secret != room.secret);
    r.Host("new_party");
    CHECK(r.party.Online().room.secret != room.secret);
    r.Host("online", ",\"on\":true");
    CHECK(r.game.online == 1);
}
