#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>
#include "src/Net/discord_join.h"
#include "src/Net/lan_play.h"
#include "src/Net/liveless_rooms.h"

// What online play's overlays show, apart from drawing them (online_overlay.h,
// rooms_screen.h): the banners and the order they come and go in, the Rooms
// menu's items and heading for the connection's state, and what changes in
// Discord's and Rooms' status make a banner of, and LAN GAMES' rows. No ImGui
// and no networking: the statuses are handed in.

namespace band3::launcher::ui {

using OnlineClock = std::chrono::steady_clock;

// A slim note at the top of the screen, which needs no answer.
struct Banner {
    // a banner with the same key takes this one's place (the next step of the
    // same thing); End takes it down early
    std::string key;
    std::string title;
    std::string line;
    // drawn in the warning colour, and up for longer
    bool error = false;
    // the title in RB3's yellow: something to celebrate (an achievement),
    // which arrives with a shine and stays up longer
    bool highlight = false;
    // a picture beside the text, by a key the drawing's caller knows
    // ("achievement:25"); with one the text sits left of centre. Empty for none.
    std::string icon;
    // a smaller line under `line`, in the muted colour (what the achievement was for)
    std::string detail;
    // no banner: the one with `key` goes now
    bool end = false;
    // Set by BannerQueue::Showing, for its entrance and exit: seconds since it
    // first showed (a new step's text doesn't start it again), and until it goes
    float age = 0;
    float left = 0;
};

// The banners: at most two showing at once, oldest first; one more waits for
// a place, its time starting when it shows. Each goes after kShowFor (a
// highlight after kHighlightFor, an error after kErrorFor) or when its step
// ends.
class BannerQueue {
public:
    static constexpr auto kShowFor = std::chrono::seconds(4);
    static constexpr auto kHighlightFor = std::chrono::seconds(6);
    static constexpr auto kErrorFor = std::chrono::seconds(8);
    static constexpr size_t kMaxShown = 2;

    // A new banner, or the next step of one with its key: that one's text
    // changes where it is, and its time starts again.
    void Show(Banner banner, OnlineClock::time_point now);
    // Its step finished: the banner with `key` goes now.
    void End(std::string_view key);
    // The banners showing at `now`: the ones out of time go, and those
    // waiting take their places.
    std::vector<Banner> Showing(OnlineClock::time_point now);
    bool Empty() const { return entries_.empty(); }

private:
    struct Entry {
        Banner banner;
        bool shown = false;
        // when it last changed (its time runs from here), and first showed
        OnlineClock::time_point since{};
        OnlineClock::time_point appeared{};
    };
    void Promote(OnlineClock::time_point now);
    std::deque<Entry> entries_;
};

// The Rooms menu (rooms_screen.h): its items for the connection's state.
// CHECK PORT is there while logged in to a server that checks ports, with the
// game online. `rooms_on` is liveless_rooms; `lan_on`, LAN Play (liveless),
// whose LAN GAMES follows JOIN A FRIEND. The menu opens for either, so with
// Rooms off it's the LAN's alone.
enum class RoomsItem { kJoin, kLanGames, kCheckPort, kReconnect, kClose };
std::vector<RoomsItem> RoomsItems(const rooms::Status& status, bool rooms_on, bool lan_on);
std::string_view RoomsItemLabel(RoomsItem item);

// What tops the Rooms menu: YOUR CODE and the code while logged in;
// otherwise what the connection is doing, or what went wrong.
struct RoomsHeading {
    std::string label;
    // the code, drawn large; empty while there's none
    std::string code;
    // a line under the label (an error), in the warning colour when `error`
    std::string detail;
    bool error = false;
};
// With Rooms off and LAN Play on, LAN PLAY, and no code.
RoomsHeading RoomsHeadingFor(const rooms::Status& status, bool rooms_on, bool lan_on);

// LAN GAMES' list (rooms_screen.h): a row for each host heard, in the list's
// order, its name over "2/4 players · 192.168.1.20". With none, one row that
// can't be picked (session 0): it's looking, or why it can't.
struct LanRow {
    std::string name, detail;
    uint64_t session = 0;
};
std::vector<LanRow> LanRows(const lan::Status& status);

// The line atop LAN GAMES' list: whether others on the network can join this
// game (it's announced, under player 1's name), or why not in a player's
// words (lan::Status::unannounced). `going_online`: the overshell's LAN Play
// just asked the game to go online, so offline is a step on the way. Empty
// while LAN Play isn't running, which the list's own row says.
std::string LanShownLine(const lan::Status& status, bool going_online);

// The small line under the menu: the server and its state, and the port
// warning when `liveless_port` isn't the 9103 joins by code go to.
std::string RoomsFooter(const rooms::Status& status, int liveless_port);

// The line under it while logged in: whether players reach this game on its
// port ("Port 9103: open"), or when that'll be known (once online, once the
// router has opened it). Empty when there's nothing to say.
std::string RoomsPortLine(const rooms::Status& status, int liveless_port);

// Discord's status as banners: the worker's notices (going online, a friend
// joining, joining a friend's game, why one couldn't go), each a step of one
// banner. "Going online..." ends when the accept it's for does.
class DiscordBanners {
public:
    void Update(const discord_join::Status& status, BannerQueue& banners, OnlineClock::time_point now);

private:
    uint64_t seen_notice_ = 0;
    bool accepting_ = false;
};

// Rooms' status as banners, after a join this game asked for (Asked): going
// online for it, the game found, and the client's errors as they come. And
// each port check that finds the port closed.
class RoomsBanners {
public:
    // a join by `code` asked for; `error` when it couldn't even be asked
    void Asked(const std::string& code, const std::string& error, BannerQueue& banners,
               OnlineClock::time_point now);
    // `lan_join`: the join waiting or failing is LAN Play's (LanBanners::Active),
    // whose banners say so: its wait and error are taken in without a banner
    void Update(const rooms::Status& status, BannerQueue& banners, OnlineClock::time_point now,
                bool lan_join = false);

private:
    bool seen_ = false;
    bool waiting_ = false;
    std::string join_user_;
    uint32_t join_ipv4_ = 0;
    std::string error_;
    std::string join_error_;
    rooms::PortCheck port_check_ = rooms::PortCheck::kNotChecked;
};

// Liveless' join from outside the game's menus (liveless_join::GetStatus), as
// the banners need it: waiting for the game to go online, and why the last
// join that waited didn't happen.
struct JoinWait {
    bool waiting = false;
    std::string error;
};

// A join picked from LAN GAMES as banners titled LAN Play, whether or not
// Rooms is on: "Going online to join..." while it waits for the game to go
// online, "Joining <host>..." as the invite goes, and the error if it fails.
// An invite can fail just after the wait ends, so an error up to kWatchFor
// later is still this join's; after that it's another's (Discord's, Rooms').
class LanBanners {
public:
    static constexpr auto kWatchFor = std::chrono::seconds(10);

    // the host `name` picked; `error` when the join couldn't even be asked
    // for, else `after` is the join's state as lan::Join returned
    void Asked(const std::string& name, const std::string& error, const JoinWait& after, BannerQueue& banners,
               OnlineClock::time_point now);
    void Update(const JoinWait& join, BannerQueue& banners, OnlineClock::time_point now);
    // a LAN join's steps are showing: the wait and its error are the LAN's
    bool Active() const { return active_; }

private:
    void Show(std::string line, bool error, BannerQueue& banners, OnlineClock::time_point now);

    bool active_ = false;
    bool waiting_ = false;
    std::string name_;
    // the error before this join's (liveless_join keeps the last until a new join)
    std::string error_;
    OnlineClock::time_point until_{};
};

}
