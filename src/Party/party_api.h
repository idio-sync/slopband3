#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "autopilot.h"
#include "band_picks.h"
#include "party_band.h"
#include "menu_lock.h"
#include "party_queue.h"
#include "party_screen.h"

// What the party pages (web/party.html, host.html, board.html) say to band3
// and hear back: JSON in, JSON out. It holds the queue, who the host's phones
// are, and what the host set, and asks the game for things through Control.
// Apart from the game and the sockets, so it can be unit tested and run
// without the game (tools/party_sim). Not thread safe: party.cpp locks it.

namespace band3::party_queue {

struct CallArgs;  // a call's JSON, party_api.cpp's own

// a song the game has, for the pages' search
struct CatalogSong {
    Song song;
    std::string genre;
    int32_t year = 0;
    // each part's difficulty, 0 (Warmup) to 6 (Impossible), -1 without the part;
    // the harmonies have the vocals'
    std::array<int8_t, kParts> tiers{-1, -1, -1, -1, -1, -1, -1};
};
// The parts of `tiers` (as /song_details names them) and vocal_parts
void SetParts(CatalogSong& song, const std::vector<std::pair<std::string, int32_t>>& tiers,
              int32_t vocal_parts);

// what the host set for the game, beside the queue's Rules
struct HostSettings {
    LockRules lock;
    // the next song starts by itself, after this long at the results or the
    // song list with one waiting
    bool auto_next = true;
    int auto_delay_s = 20;
    // whose controller the menus' buttons are pressed as: 1-4, 0 the first connected
    int menu_player = 0;
    ScreenRules screen;
    bool no_fail = true;
    bool keep_playing = true;  // the song goes on while someone joining it chooses
    // choosing parts, a player who presses nothing for this long while others
    // are ready is taken out of the band; 0 for never
    int drop_idle_s = 30;
};

// the game as the pages show it
struct GameView {
    std::string screen;
    bool in_game = false;
    bool paused = false;
    std::string shortname, title, artist;  // of the song playing
    int32_t position_ms = -1;
    int32_t length_ms = 0;
    int64_t score = 0;
    std::array<bool, Remote::kPlayers> controllers{};
    std::array<BandMember, Remote::kPlayers> band{};
    int volume = 100;
    bool muted = false;
    std::string venue;
    std::vector<std::string> venues;  // the choices
    std::string url;  // where a phone here opens the guests' page; empty when none can
    double idle_s = 1e9;  // since anyone pressed anything
};

// The guests' page online (party_relay.h): the party's place on band3's server
struct OnlineRoom {
    std::string code;    // 8 letters and digits, the end of its address
    std::string secret;  // proves the party is this band3's
    bool operator==(const OnlineRoom&) const = default;
};
// how that's going, for the host's page
struct OnlineStatus {
    bool on = false;
    bool connected = false;
    int phones = 0;       // with the page open
    std::string url;      // its address
    std::string problem;  // why it isn't connected
};
// what the server passes on to phones
struct OnlineState {
    OnlineRoom room;
    std::string shared;  // what every page shows
    std::string key;     // the same without how far the song is: when this changes, it's news
    int32_t position_ms = -1;
    bool moving = false;  // the song is playing, so its position goes on by itself
    uint64_t revision = 0;  // OnlineGuests has changed when this has
    std::string songs;      // the song list's ID; empty with none
};

class Party {
public:
    using Clock = std::chrono::steady_clock;

    // What the host asks of the game. All return at once.
    class Control {
    public:
        virtual ~Control() = default;
        // `player` 1-4 or 0 for the first connected; false without one
        virtual bool Press(int player, uint16_t buttons) = 0;
        // takes a player (1-4) out of the game's band
        virtual void Leave(int player) = 0;
        virtual void Pause() = 0;
        virtual void Resume() = 0;
        virtual void SetVolume(int percent) = 0;
        virtual void SetMuted(bool muted) = 0;
        // false for a venue that isn't one of the choices
        virtual bool SetVenue(const std::string& venue) = 0;
        // 128 random bits as hex
        virtual std::string NewToken() = 0;
        // party_online, kept in the settings
        virtual void SetOnline(bool on) = 0;
        // a banner on the game's screen
        virtual void Announce(const std::string& title, const std::string& line, const std::string& detail) = 0;
    };

    explicit Party(Control& control) : control_(control) {}

    // The host's PIN (party_host_pin). A changed one signs every host out.
    // Empty, nobody can be the host.
    void SetPin(std::string pin);
    void SetCatalog(std::vector<CatalogSong> songs);
    bool HasCatalog() const { return !catalog_.empty(); }
    // GET /party/songs, made once for each catalog
    std::shared_ptr<const std::string> CatalogJson() const { return catalog_json_; }
    // the guests on the song playing, or the one being started
    BandNames Names() const;
    // what the players choosing parts for the song being started signed up for
    BandPicks Picks() const;
    // VocalsSignUp for the song being started
    std::optional<int> Singer() const;
    // A song from the queue is on, or on its way: the host's No Fail is for
    // those, and leaves anyone's own songs alone
    bool QueuedSong() const;
    // how many songs have been started from the queue
    int Starts() const { return starts_; }

    // POST /party/api: `body` as sent, from the address `client`. Always JSON:
    // {"ok":true,...} or {"ok":false,"error":"..."}, and the state either way.
    // `online`: from a phone somewhere else, by way of the server, with `client`
    // its phone's ID. It can only ever be a guest's, and the state isn't sent.
    std::string Call(std::string_view body, const std::string& client, int64_t unix_now, Clock::time_point now,
                     bool online = false);

    // The guests' page online. A room is made the first time it's asked for.
    OnlineState Online();
    // each guest's own part of the page, by their phone's token
    std::vector<std::pair<std::string, std::string>> OnlineGuests() const;
    void SetOnlineStatus(OnlineStatus status) { online_ = std::move(status); }
    // where a phone opens the guests' page: online while that works
    const std::string& GuestUrl() const { return online_.connected ? online_.url : game_.url; }

    // Often, with the game as it is: follows which song plays, runs the
    // autopilot, starts the next song when it's set to
    void Tick(const GameView& game, Autopilot::Game& pilot, int64_t unix_now, Clock::time_point now);

    // what the game's screen shows of it (the address and Wi-Fi are the caller's)
    ScreenInfo Screen(Clock::time_point now) const;

    // What the instruments may press. The queue screen locks the menus, also
    // while it's aside for the host's remote. The host's own lock holds while
    // the queue has a song, or is playing one: with none, the menus are how
    // anyone plays. Neither does with the queue screen taken down by the host.
    LockRules Lock(Clock::time_point now) const;

    const HostSettings& Settings() const { return settings_; }
    const Queue& TheQueue() const { return queue_; }
    const Autopilot& ThePilot() const { return pilot_; }

    // changes whenever something to save has
    uint64_t Revision() const { return queue_.Revision() + revision_; }
    std::string Save() const;
    // `same_party` false keeps what the host set, and starts over otherwise
    bool Load(std::string_view text, bool same_party);

private:
    struct Caller {
        int guest = 0;
        bool host = false;
    };
    std::string HostCall(std::string_view what, const CallArgs& args, Clock::time_point now, int64_t unix_now);
    std::string GuestCall(std::string_view what, const CallArgs& args, int guest);
    std::string Login(std::string_view pin, const std::string& client, Clock::time_point now, std::string& token);
    std::string StateJson(const Caller& caller, Clock::time_point now) const;
    // the rules, the game, the queue and what's been played
    std::string CommonJson(const GameView& game, const std::vector<int>& order,
                           const std::vector<std::array<bool, kParts>>* yields, size_t history) const;
    std::string MeJson(const Guest& me) const;
    void NewCode();
    // `yields`: the parts the caller may take from whoever has them; null for none
    std::string EntryState(const Entry& entry, const std::array<bool, kParts>* yields) const;
    std::string StartEntry(int entry, Clock::time_point now);
    void SetDifficulties(const CallArgs& args, int guest);
    // `aside` false: as if the host weren't using the remote
    ScreenKind Showing(Clock::time_point now, bool aside = true) const;
    // where the queue screen can be: the song list and the results
    bool BetweenSongs() const;
    // the players whose open panels would take the button that starts a song
    std::string PanelsInTheWay() const;
    // the song playing is nearly over
    bool Soon() const;
    // A host's phone is signed in. Until one is, guests can fill the queue but
    // the game stays the players' own.
    bool HostIn() const { return !hosts_.empty(); }
    // whether the queue has the game yet: not until a host is in and, at the
    // menus, nobody is pressing anything
    void Settle(bool in_song);
    // choosing parts: warns, then drops, whoever is holding up the rest
    void DropIdle(Clock::time_point now);
    // the entry whose players should be at their instruments; 0 for none
    int Up() const;
    void Follow(int64_t unix_now, Clock::time_point now);
    // starts the next song by itself; `between_songs` at the results or the song list
    void AutoStart(bool in_song, bool between_songs, Clock::time_point now);
    std::string Lineup(const Entry& entry) const;
    void Touch() { revision_++; }
    // passes a song over once it has failed enough
    void NoteFailure(int entry);

    Control& control_;
    Queue queue_;
    HostSettings settings_;
    Autopilot pilot_;
    GameView game_;
    std::string pin_;
    std::vector<std::string> hosts_;  // tokens of the phones signed in as the host
    std::vector<CatalogSong> catalog_;
    std::unordered_map<std::string, size_t> by_shortname_;
    std::shared_ptr<const std::string> catalog_json_ = std::make_shared<const std::string>("{\"version\":0,\"songs\":[]}");
    int catalog_version_ = 0;
    std::string catalog_id_;  // the same for the same songs, whatever the version
    OnlineRoom room_;
    OnlineStatus online_;
    uint64_t revision_ = 1;

    struct Misses {
        int count = 0;
        Clock::time_point last{};
    };
    std::map<std::string, Misses> misses_;  // wrong PINs by address

    int starting_ = 0;  // the entry the autopilot is starting, or last did
    int starts_ = 0;
    PadGuests pad_guests_{};
    bool was_in_song_ = false;
    std::string last_screen_;
    std::string named_screen_;  // the last with a name: there's none between two
    std::optional<Clock::time_point> menus_used_;  // by the host's remote
    std::optional<bool> queue_screen_;  // the host put it up or took it down, until the next song
    std::optional<Clock::time_point> results_since_;
    bool said_soon_ = false;  // the next players have been told, this song
    std::optional<Clock::time_point> auto_since_;  // a song has been waiting to start
    bool auto_done_ = false;     // its automatic start was made or called off
    bool auto_running_ = false;  // the autopilot is on one
    // The host took over, or a song was backed out of before it began: none
    // starts by itself until the host starts one
    bool held_ = false;
    bool clock_started_ = false;  // the song's clock has been at its start
    bool settled_ = false;      // Settle
    bool asked_host_ = false;   // the game has said a host is needed
    std::map<int, int> fails_;  // songs' automatic starts that failed, by entry
    std::optional<Clock::time_point> parts_since_;  // the players have been choosing
    std::array<bool, Remote::kPlayers> warned_{}, dropped_{};  // DropIdle's, this time
};

}  // namespace band3::party_queue
