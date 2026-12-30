// Checks what online play's overlays show (src/Launcher/ui/online_model.h):
// the banners' queue and timing, the Rooms menu's items and heading for each
// connection state (with LAN Play's LAN Games, and the LAN list's rows), the
// banners Discord's and Rooms' status make; and the
// on-screen keyboard's code mode (onscreen_keyboard.h), which Rooms codes are
// typed with.

#include <doctest/doctest.h>
#include <string>
#include "src/Launcher/ui/onscreen_keyboard.h"
#include "src/Launcher/ui/online_model.h"
#include "src/Net/lan_play.h"

using namespace band3::launcher::ui;
using namespace std::chrono_literals;
using Result = OnScreenKeyboard::Result;

namespace {

const OnlineClock::time_point t0 = OnlineClock::time_point{} + std::chrono::hours(1);

std::vector<std::string> Lines(BannerQueue& q, OnlineClock::time_point now) {
    std::vector<std::string> out;
    for (const Banner& b : q.Showing(now)) out.push_back(b.line);
    return out;
}

band3::rooms::Status Rooms(band3::rooms::State state) {
    band3::rooms::Status s;
    s.state = state;
    s.server = "rooms.example";
    return s;
}

}  // namespace

TEST_CASE("a banner shows for about 4 s, an error for about 8") {
    BannerQueue q;
    q.Show({.key = "a", .title = "Discord", .line = "Going online..."}, t0);
    q.Show({.key = "b", .title = "Rooms", .line = "Finish the song first", .error = true}, t0);
    CHECK(Lines(q, t0 + 3900ms) == std::vector<std::string>{"Going online...", "Finish the song first"});
    CHECK(Lines(q, t0 + 4s) == std::vector<std::string>{"Finish the song first"});
    CHECK(Lines(q, t0 + 7900ms).size() == 1);
    CHECK(Lines(q, t0 + 8s).empty());
    CHECK(q.Empty());
}

TEST_CASE("a highlighted banner (an achievement) stays up for about 6 s") {
    BannerQueue q;
    q.Show({.key = "achievement 25", .title = "Achievement unlocked", .line = "Rock Out Loud", .highlight = true}, t0);
    CHECK(Lines(q, t0 + 5900ms).size() == 1);
    CHECK(Lines(q, t0 + 6s).empty());
}

TEST_CASE("a banner that only ends one takes it down and shows nothing") {
    BannerQueue q;
    q.Show({.key = "hover", .title = "Add songs", .line = "Drop to add songs"}, t0);
    q.Show({.key = "hover", .end = true}, t0 + 1s);
    CHECK(q.Empty());
    q.Show({.key = "hover", .end = true}, t0 + 2s);
    CHECK(Lines(q, t0 + 2s).empty());
}

TEST_CASE("at most two banners show; a third waits, its time starting when it shows") {
    BannerQueue q;
    q.Show({.key = "a", .title = "T", .line = "one"}, t0);
    q.Show({.key = "b", .title = "T", .line = "two"}, t0 + 1s);
    q.Show({.key = "c", .title = "T", .line = "three"}, t0 + 2s);
    CHECK(Lines(q, t0 + 2s) == std::vector<std::string>{"one", "two"});
    // "one" goes at 4 s and "three" takes its place, for 4 s from then
    CHECK(Lines(q, t0 + 4s) == std::vector<std::string>{"two", "three"});
    CHECK(Lines(q, t0 + 5s) == std::vector<std::string>{"three"});
    CHECK(Lines(q, t0 + 7900ms) == std::vector<std::string>{"three"});
    CHECK(Lines(q, t0 + 8s).empty());
}

TEST_CASE("a banner's next step takes its place, and ending the step takes it down") {
    BannerQueue q;
    q.Show({.key = "discord", .title = "T", .line = "Going online..."}, t0);
    q.Show({.key = "rooms", .title = "T", .line = "Asking for HOST0001..."}, t0 + 1s);
    q.Show({.key = "discord", .title = "T", .line = "Stagehand is joining"}, t0 + 3s);
    // same place, time from the new step
    CHECK(Lines(q, t0 + 6s) == std::vector<std::string>{"Stagehand is joining"});
    CHECK(Lines(q, t0 + 6900ms).size() == 1);
    q.End("discord");
    CHECK(Lines(q, t0 + 6900ms).empty());
    // an error as the next step stays longer
    q.Show({.key = "rooms", .title = "T", .line = "Going online to join..."}, t0 + 10s);
    q.Show({.key = "rooms", .title = "T", .line = "the game didn't go online", .error = true}, t0 + 11s);
    CHECK(Lines(q, t0 + 18s).size() == 1);
    CHECK(Lines(q, t0 + 19s).empty());
}

TEST_CASE("a banner says how long it's shown and how long it has left; a next step doesn't start it again") {
    BannerQueue q;
    q.Show({.key = "nudge", .title = "Music video", .line = "Offset +0.050 s, saved"}, t0);
    auto shown = q.Showing(t0 + 1s);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].age == doctest::Approx(1.0));
    CHECK(shown[0].left == doctest::Approx(3.0));
    // the next press: its text and time are new, its entrance isn't
    q.Show({.key = "nudge", .title = "Music video", .line = "Offset +0.100 s, saved"}, t0 + 2s);
    shown = q.Showing(t0 + 2500ms);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].line == "Offset +0.100 s, saved");
    CHECK(shown[0].age == doctest::Approx(2.5));
    CHECK(shown[0].left == doctest::Approx(3.5));
}

TEST_CASE("the Rooms menu offers Reconnect only while disconnected or failed") {
    using band3::rooms::State;
    const std::vector<RoomsItem> usual{RoomsItem::kJoin, RoomsItem::kClose};
    const std::vector<RoomsItem> broken{RoomsItem::kJoin, RoomsItem::kReconnect, RoomsItem::kClose};
    CHECK(RoomsItems(Rooms(State::kLoggedIn), true, false) == usual);
    CHECK(RoomsItems(Rooms(State::kConnecting), true, false) == usual);
    CHECK(RoomsItems(Rooms(State::kConnected), true, false) == usual);
    CHECK(RoomsItems(Rooms(State::kDisconnected), true, false) == broken);
    CHECK(RoomsItems(Rooms(State::kFailed), true, false) == broken);
    // Rooms off: nothing to join with
    CHECK(RoomsItems(Rooms(State::kOff), true, false) == std::vector<RoomsItem>{RoomsItem::kClose});
    CHECK(RoomsItemLabel(RoomsItem::kJoin) == "Join a Friend");
    CHECK(RoomsItemLabel(RoomsItem::kReconnect) == "Reconnect");
}

TEST_CASE("the Rooms menu offers Check Port online, with a server that checks ports") {
    using band3::rooms::State;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.port_check_supported = true;
    // offline: the check is of the port the game plays online on
    CHECK(RoomsItems(s, true, false) == std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kClose});
    s.game_socket_seen = true;
    CHECK(RoomsItems(s, true, false) ==
          std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kCheckPort, RoomsItem::kClose});
    CHECK(RoomsItemLabel(RoomsItem::kCheckPort) == "Check Port");
    s.port_check_supported = false;
    CHECK(RoomsItems(s, true, false) == std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kClose});
}

TEST_CASE("with Rooms off the menu offers LAN Games alone") {
    using band3::rooms::State;
    const band3::rooms::Status off = Rooms(State::kOff);
    CHECK(RoomsItems(off, false, true) == std::vector<RoomsItem>{RoomsItem::kLanGames, RoomsItem::kClose});
    CHECK(RoomsItemLabel(RoomsItem::kLanGames) == "LAN Games");
    // neither: nothing to join with
    CHECK(RoomsItems(off, false, false) == std::vector<RoomsItem>{RoomsItem::kClose});
    // the heading: no code, no Rooms advice
    const RoomsHeading h = RoomsHeadingFor(off, false, true);
    CHECK(h.label == "LAN Play");
    CHECK(h.code.empty());
    CHECK(h.detail.empty());
    CHECK_FALSE(h.error);
    CHECK(RoomsHeadingFor(off, false, false).label == "Rooms are off");
}

TEST_CASE("with Rooms and LAN Play on, LAN Games comes right after Join a Friend") {
    using band3::rooms::State;
    CHECK(RoomsItems(Rooms(State::kLoggedIn), true, true) ==
          std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kLanGames, RoomsItem::kClose});
    CHECK(RoomsItems(Rooms(State::kFailed), true, true) ==
          std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kLanGames, RoomsItem::kReconnect, RoomsItem::kClose});
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.port_check_supported = true;
    s.game_socket_seen = true;
    CHECK(RoomsItems(s, true, true) == std::vector<RoomsItem>{RoomsItem::kJoin, RoomsItem::kLanGames,
                                                              RoomsItem::kCheckPort, RoomsItem::kClose});
    // Rooms on but not running (no profile name): the LAN still is
    CHECK(RoomsItems(Rooms(State::kOff), true, true) ==
          std::vector<RoomsItem>{RoomsItem::kLanGames, RoomsItem::kClose});
    // Rooms' own heading while it's on
    CHECK(RoomsHeadingFor(Rooms(State::kConnecting), true, true).label == "Connecting...");
}

TEST_CASE("the LAN list shows each host's name, players and address, in the list's order") {
    band3::lan::Status status;
    status.running = true;
    band3::lan::HostEntry zed;
    zed.announcement.session = 0x1111;
    zed.announcement.name = "Zed";
    zed.announcement.players = 2;
    zed.announcement.max_players = 4;
    zed.address = 0x1401A8C0;  // 192.168.1.20, network order
    band3::lan::HostEntry amy;
    amy.announcement.session = 0x2222;
    amy.announcement.name = "Amy";
    amy.announcement.players = 1;
    amy.announcement.max_players = 4;
    amy.address = 0x0100000A;  // 10.0.0.1
    status.hosts = {zed, amy};
    const std::vector<LanRow> rows = LanRows(status);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "Zed");
    CHECK(rows[0].detail == "2/4 players \xC2\xB7 192.168.1.20");
    CHECK(rows[0].session == 0x1111);
    CHECK(rows[1].name == "Amy");
    CHECK(rows[1].detail == "1/4 players \xC2\xB7 10.0.0.1");
    CHECK(rows[1].session == 0x2222);
}

TEST_CASE("an empty LAN list says it's looking, and why it can't when it can't") {
    band3::lan::Status status;
    status.running = true;
    std::vector<LanRow> rows = LanRows(status);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].name == "Looking for games on this network...");
    CHECK(rows[0].detail.empty());
    // nothing to join
    CHECK(rows[0].session == 0);
    status.running = false;
    status.error = "UDP port 9110 couldn't be opened (error 10048)";
    rows = LanRows(status);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].name == "Can't look for games on this network");
    CHECK(rows[0].detail == "UDP port 9110 couldn't be opened (error 10048)");
    CHECK(rows[0].session == 0);
}

TEST_CASE("the LAN list's top line says whether others can join this game") {
    using band3::lan::Unannounced;
    band3::lan::Status status;
    status.running = true;
    status.announcing = true;
    status.unannounced = Unannounced::kNone;
    status.name = "host";
    CHECK(LanShownLine(status, false) == "Others on this network can join you as host");
    // gone online since the overshell's LAN Play asked
    CHECK(LanShownLine(status, true) == "Others on this network can join you as host");
    status.name.clear();
    CHECK(LanShownLine(status, false) == "Others on this network can join you");

    status.announcing = false;
    const auto line = [&](Unannounced why, bool going_online = false) {
        status.unannounced = why;
        return LanShownLine(status, going_online);
    };
    CHECK(line(Unannounced::kOffline, true) == "Going online...");
    CHECK(line(Unannounced::kOffline) == "Not shown to others until you're online");
    CHECK(line(Unannounced::kSettingOff) == "Not shown to others: Show this game on the LAN is off");
    // the setting decides, going online or not
    CHECK(line(Unannounced::kSettingOff, true) == "Not shown to others: Show this game on the LAN is off");
    CHECK(line(Unannounced::kJoinedOther) == "Not shown to others while you're in another band");
    CHECK(line(Unannounced::kInSong) == "Not shown to others during a song");
    CHECK(line(Unannounced::kBandFull) == "Not shown to others: your band is full");
    CHECK(line(Unannounced::kNoPrivateNetwork) == "Not shown to others: this PC isn't on a private network");
}

TEST_CASE("the LAN list has no top line while LAN Play isn't running") {
    band3::lan::Status status;
    status.running = false;
    status.error = "UDP port 9110 couldn't be opened (error 10048)";
    CHECK(LanShownLine(status, false).empty());
    CHECK(LanShownLine(status, true).empty());
}

TEST_CASE("the Rooms menu's port line says whether players reach the game") {
    using band3::rooms::PortCheck;
    using band3::rooms::State;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: checked once you're online");
    s.game_socket_seen = true;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: not checked yet");
    s.port_check = PortCheck::kChecking;
    s.port_check_port = 9203;
    CHECK(RoomsPortLine(s, 9103) == "Port 9203: checking...");
    s.port_check = PortCheck::kOpen;
    CHECK(RoomsPortLine(s, 9103) == "Port 9203: open");
    s.port_check = PortCheck::kClosed;
    CHECK(RoomsPortLine(s, 9103) == "Port 9203: closed");
    s = Rooms(State::kLoggedIn);
    s.port_check = PortCheck::kUnsupported;
    CHECK(RoomsPortLine(s, 9203) == "Port 9203: this server can't check it");
    // not logged in: nothing to say
    CHECK(RoomsPortLine(Rooms(State::kConnecting), 9103).empty());
}

TEST_CASE("the Rooms menu's port line says the check waits for the router to open the port") {
    using band3::rooms::PortCheck;
    using band3::rooms::State;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.game_socket_seen = true;
    s.port_opening = true;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: opening it on the router...");
    // an earlier check's answer is old news until the port's open again
    s.port_check = PortCheck::kClosed;
    s.port_check_port = 9103;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: opening it on the router...");
    s.port_check = PortCheck::kChecking;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: checking...");
    s.port_check = PortCheck::kUnsupported;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: this server can't check it");
    s.port_check = PortCheck::kNotChecked;
    s.port_opening = false;
    CHECK(RoomsPortLine(s, 9103) == "Port 9103: not checked yet");
}

TEST_CASE("each port check that finds the port closed is a banner") {
    using band3::rooms::PortCheck;
    using band3::rooms::State;
    BannerQueue q;
    RoomsBanners r;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.port_check_port = 9103;
    r.Update(s, q, t0);
    s.port_check = PortCheck::kChecking;
    r.Update(s, q, t0 + 1s);
    CHECK(Lines(q, t0 + 1s).empty());
    s.port_check = PortCheck::kClosed;
    r.Update(s, q, t0 + 4s);
    const auto shown = q.Showing(t0 + 4s);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].line == "Friends can't reach you: UDP 9103 is closed. Forward it on your router.");
    CHECK(shown[0].error);
    // the same result again is no news; another check's is
    r.Update(s, q, t0 + 5s);
    CHECK(Lines(q, t0 + 20s).empty());
    s.port_check = PortCheck::kChecking;
    r.Update(s, q, t0 + 40s);
    s.port_check = PortCheck::kClosed;
    r.Update(s, q, t0 + 43s);
    CHECK(Lines(q, t0 + 43s).size() == 1);
    // open isn't a banner, nor a result from before the overlay looked
    s.port_check = PortCheck::kOpen;
    r.Update(s, q, t0 + 80s);
    CHECK(Lines(q, t0 + 80s).empty());
    RoomsBanners fresh;
    s.port_check = PortCheck::kClosed;
    fresh.Update(s, q, t0 + 90s);
    CHECK(Lines(q, t0 + 90s).empty());
}

TEST_CASE("the Rooms menu's heading follows the connection") {
    using band3::rooms::State;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.code = "HOST0001";
    RoomsHeading h = RoomsHeadingFor(s, true, false);
    CHECK(h.label == "Your code");
    CHECK(h.code == "HOST0001");
    CHECK_FALSE(h.error);
    CHECK(RoomsHeadingFor(Rooms(State::kConnecting), true, false).label == "Connecting...");
    CHECK(RoomsHeadingFor(Rooms(State::kConnected), true, false).label == "Connecting...");
    s = Rooms(State::kDisconnected);
    s.retry_in_s = 10;
    s.error = "the server closed the connection";
    h = RoomsHeadingFor(s, true, false);
    CHECK(h.label == "Reconnecting in 10 s");
    CHECK(h.detail == "the server closed the connection");
    CHECK(h.error);
    CHECK(h.code.empty());
    s = Rooms(State::kFailed);
    s.error = "login refused";
    h = RoomsHeadingFor(s, true, false);
    CHECK(h.label == "Not connected");
    CHECK(h.detail == "login refused");
    CHECK(RoomsHeadingFor(Rooms(State::kOff), true, false).label == "Rooms are off");
}

TEST_CASE("the Rooms menu's footer names the server and warns of another port") {
    using band3::rooms::State;
    CHECK(RoomsFooter(Rooms(State::kLoggedIn), 9103) == "rooms.example, logged in");
    CHECK(RoomsFooter(Rooms(State::kDisconnected), 9203) ==
          "rooms.example, disconnected. liveless_port is 9203, but joins by code come to 9103");
}

TEST_CASE("Discord's notices become one banner, each the next step") {
    BannerQueue q;
    DiscordBanners d;
    band3::discord_join::Status s;
    d.Update(s, q, t0);
    CHECK(Lines(q, t0).empty());
    s.notice = "Going online...";
    s.notice_id = 1;
    s.notice_at = t0;
    s.accepting_user = "2";
    d.Update(s, q, t0);
    CHECK(Lines(q, t0) == std::vector<std::string>{"Going online..."});
    // nothing new, nothing more
    d.Update(s, q, t0 + 1s);
    CHECK(Lines(q, t0 + 1s).size() == 1);
    s.notice = "Stagehand is joining";
    s.notice_id = 2;
    s.accepting_user.clear();
    d.Update(s, q, t0 + 2s);
    const auto shown = q.Showing(t0 + 2s);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].line == "Stagehand is joining");
    CHECK(shown[0].title == "Discord");
    // an error notice is an error banner
    s.notice = "Finish the song first";
    s.notice_error = true;
    s.notice_id = 3;
    d.Update(s, q, t0 + 3s);
    CHECK(q.Showing(t0 + 3s)[0].error);
}

TEST_CASE("an accept that ends without news takes Going online down") {
    BannerQueue q;
    DiscordBanners d;
    band3::discord_join::Status s;
    s.notice = "Going online...";
    s.notice_id = 1;
    s.notice_at = t0;
    s.accepting_user = "2";
    d.Update(s, q, t0);
    s.accepting_user.clear();
    d.Update(s, q, t0 + 1s);
    CHECK(Lines(q, t0 + 1s).empty());
}

TEST_CASE("an old Discord notice isn't news to the overlay") {
    BannerQueue q;
    DiscordBanners d;
    band3::discord_join::Status s;
    s.notice = "Stagehand is joining";
    s.notice_id = 4;
    s.notice_at = t0;
    d.Update(s, q, t0 + 10s);
    CHECK(Lines(q, t0 + 10s).empty());
}

TEST_CASE("a Rooms join's steps and errors become banners") {
    using band3::rooms::State;
    BannerQueue q;
    RoomsBanners r;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    s.error = "an old error";
    r.Update(s, q, t0);
    CHECK(Lines(q, t0).empty());
    r.Asked("HOST0001", "", q, t0);
    CHECK(Lines(q, t0) == std::vector<std::string>{"Asking for HOST0001..."});
    s.join_waiting_online = true;
    r.Update(s, q, t0 + 1s);
    CHECK(Lines(q, t0 + 1s) == std::vector<std::string>{"Going online to join..."});
    s.join_waiting_online = false;
    s.last_join_user = "host";
    s.last_join_ipv4 = 0x0100007F;
    r.Update(s, q, t0 + 2s);
    CHECK(Lines(q, t0 + 2s) == std::vector<std::string>{"Joining host..."});
    s.error = "no game with code NOPE0000";
    r.Update(s, q, t0 + 3s);
    const auto shown = q.Showing(t0 + 3s);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].error);
    CHECK(shown[0].line == "no game with code NOPE0000");
    // a join that couldn't be asked for at all
    r.Asked("HOST0001", "finish the song first: joins work from the menus", q, t0 + 20s);
    CHECK(q.Showing(t0 + 20s)[0].error);
}

namespace {

std::vector<std::string> Titles(BannerQueue& q, OnlineClock::time_point now) {
    std::vector<std::string> out;
    for (const Banner& b : q.Showing(now)) out.push_back(b.title);
    return out;
}

}  // namespace

TEST_CASE("a LAN join that goes online first says so, then that it's joining") {
    BannerQueue q;
    LanBanners lan;
    lan.Update({}, q, t0);
    // offline: lan::Join took the game online, and the join waits for it
    lan.Asked("host", "", JoinWait{.waiting = true}, q, t0 + 1s);
    CHECK(Lines(q, t0 + 1s) == std::vector<std::string>{"Going online to join..."});
    CHECK(Titles(q, t0 + 1s) == std::vector<std::string>{"LAN Play"});
    CHECK(lan.Active());
    lan.Update(JoinWait{.waiting = true}, q, t0 + 3s);
    CHECK(Lines(q, t0 + 3s) == std::vector<std::string>{"Going online to join..."});
    // online: the invite goes
    lan.Update(JoinWait{}, q, t0 + 4s);
    CHECK(Lines(q, t0 + 4s) == std::vector<std::string>{"Joining host..."});
    CHECK(Titles(q, t0 + 4s) == std::vector<std::string>{"LAN Play"});
    // and it's over: a later wait's error is another join's
    lan.Update(JoinWait{}, q, t0 + 4s + LanBanners::kWatchFor);
    CHECK_FALSE(lan.Active());
    lan.Update(JoinWait{.error = "the game didn't go online"}, q, t0 + 30s);
    CHECK(Lines(q, t0 + 30s).empty());
}

TEST_CASE("a LAN join while online is joining at once") {
    BannerQueue q;
    LanBanners lan;
    lan.Asked("Zed", "", JoinWait{}, q, t0);
    CHECK(Lines(q, t0) == std::vector<std::string>{"Joining Zed..."});
    CHECK(Titles(q, t0) == std::vector<std::string>{"LAN Play"});
    // a wait that only shows once the menu has looked again
    LanBanners late;
    BannerQueue q2;
    late.Asked("Zed", "", JoinWait{}, q2, t0);
    late.Update(JoinWait{.waiting = true}, q2, t0 + 100ms);
    CHECK(Lines(q2, t0 + 100ms) == std::vector<std::string>{"Going online to join..."});
}

TEST_CASE("a LAN join's errors are banners, whenever they come") {
    BannerQueue q;
    LanBanners lan;
    // one that couldn't be asked for
    lan.Asked("host", "that game isn't on the LAN any more", JoinWait{}, q, t0);
    auto shown = q.Showing(t0);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].title == "LAN Play");
    CHECK(shown[0].line == "that game isn't on the LAN any more");
    CHECK(shown[0].error);
    CHECK_FALSE(lan.Active());
    // one whose wait for the game to go online ran out
    lan.Asked("host", "", JoinWait{.waiting = true}, q, t0 + 20s);
    lan.Update(JoinWait{.error = "the game didn't go online: check player 1's overshell"}, q, t0 + 50s);
    shown = q.Showing(t0 + 50s);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].line == "the game didn't go online: check player 1's overshell");
    CHECK(shown[0].error);
    CHECK_FALSE(lan.Active());
    // one whose invite failed just after the wait ended: the wait ends, then the error comes
    lan.Asked("host", "", JoinWait{.waiting = true}, q, t0 + 80s);
    lan.Update(JoinWait{}, q, t0 + 81s);
    CHECK(Lines(q, t0 + 81s) == std::vector<std::string>{"Joining host..."});
    lan.Update(JoinWait{.error = "the invite didn't go"}, q, t0 + 81500ms);
    CHECK(Lines(q, t0 + 81500ms) == std::vector<std::string>{"the invite didn't go"});
}

TEST_CASE("a LAN join shows no Rooms banner, and Rooms' banners leave its steps to it") {
    // Rooms off: LAN Play's banners alone, none titled Rooms
    BannerQueue q;
    LanBanners lan;
    lan.Asked("host", "", JoinWait{.waiting = true}, q, t0);
    lan.Update(JoinWait{}, q, t0 + 2s);
    lan.Update(JoinWait{.error = "the invite didn't go"}, q, t0 + 3s);
    for (const std::string& title : Titles(q, t0 + 3s)) CHECK(title == "LAN Play");
    // Rooms on as well: its banners see the LAN's wait and error and say nothing of them
    using band3::rooms::State;
    BannerQueue rq;
    RoomsBanners r;
    band3::rooms::Status s = Rooms(State::kLoggedIn);
    r.Update(s, rq, t0, false);
    s.join_waiting_online = true;
    r.Update(s, rq, t0 + 1s, true);
    s.join_waiting_online = false;
    s.join_error = "the invite didn't go";
    r.Update(s, rq, t0 + 2s, true);
    // the LAN join over, the same error is no news to Rooms
    r.Update(s, rq, t0 + 20s, false);
    CHECK(Lines(rq, t0 + 20s).empty());
    // a join that isn't the LAN's (Discord's, with Rooms on) still has Rooms' banner, as before
    s.join_waiting_online = true;
    r.Update(s, rq, t0 + 30s, false);
    CHECK(Lines(rq, t0 + 30s) == std::vector<std::string>{"Going online to join..."});
}

TEST_CASE("the keyboard's code mode has letters and digits, upper case, then Delete and Done") {
    OnScreenKeyboard k;
    k.Open("", 8, OnScreenKeyboard::Mode::kCode);
    CHECK(k.Columns() == 6);
    CHECK(k.RowCount() == 7);
    CHECK(k.KeyCount() == 38);
    std::string keys;
    for (int i = 0; i < 36; i++) keys += k.Key(i).label;
    CHECK(keys == "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    CHECK(k.Key(36).label == "Delete");
    CHECK(k.Key(37).label == "Done");
    CHECK(k.Upper());
    // up from the top goes to the bottom row, whose keys cover three columns
    // each; down from Done is the column it covers
    k.Handle(Action::kUp);
    CHECK(k.Key(k.Selected()).label == "Delete");
    k.Handle(Action::kRight);
    CHECK(k.Key(k.Selected()).label == "Done");
    k.Handle(Action::kDown);
    CHECK(k.Key(k.Selected()).label == "D");
}

TEST_CASE("a code takes letters and digits alone, upper case, up to its length") {
    OnScreenKeyboard k;
    k.Open("ho-st 1\xC3\xA9", 8, OnScreenKeyboard::Mode::kCode);
    CHECK(k.Text() == "HOST1");
    k.Type("abcdefgh");
    CHECK(k.Text() == "HOST1ABC");
    // Y types no space in a code; X and Delete delete
    k.Handle(Action::kReset);
    CHECK(k.Text() == "HOST1ABC");
    k.Handle(Action::kSecondary);
    CHECK(k.Text() == "HOST1AB");
    CHECK(k.Press(36) == Result::kNone);
    CHECK(k.Text() == "HOST1A");
    CHECK(k.Press(0) == Result::kNone);
    CHECK(k.Text() == "HOST1AA");
    CHECK(k.Press(37) == Result::kDone);
    // the text keyboard is as it was
    k.Open("");
    CHECK(k.GetMode() == OnScreenKeyboard::Mode::kText);
    CHECK(k.Columns() == 7);
    CHECK_FALSE(k.Upper());
}
