#include "party_api.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>
#include "src/Net/http_request.h"
#include "src/Net/json.h"

namespace band3::party_queue {

using http::JsonString;

struct CallArgs {
    const json::Value& v;

    std::string Text(std::string_view key) const { return v[key].Text(); }
    int Int(std::string_view key, int fallback = 0) const {
        const double d = v[key].Number(fallback);
        return d >= -1e9 && d <= 1e9 ? static_cast<int>(d) : fallback;
    }
    bool Has(std::string_view key) const { return !v[key].IsNull(); }
    bool Bool(std::string_view key) const { return v[key].Bool(); }
    std::optional<Part> GetPart() const { return PartFromName(Text("part")); }
    std::vector<Part> Parts() const {
        std::vector<Part> out;
        for (const json::Value& p : v["parts"].Items()) {
            const auto part = PartFromName(p.Text());
            if (part && std::ranges::find(out, *part) == out.end()) out.push_back(*part);
        }
        return out;
    }
};

namespace {

constexpr int kMaxMisses = 5;
constexpr auto kMissPause = std::chrono::seconds(30);
constexpr size_t kMaxHosts = 8;
constexpr size_t kMaxMissAddresses = 256;

const char* Bool(bool b) { return b ? "true" : "false"; }

// as long for a wrong PIN as for a nearly right one
bool Same(std::string_view a, std::string_view b) {
    unsigned diff = a.size() == b.size() ? 0 : 1;
    for (size_t i = 0; i < a.size(); i++) {
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b.empty() ? 0 : b[i % b.size()]);
    }
    return diff == 0;
}

std::string PartsJson(uint8_t parts) {
    std::string out = "[";
    for (size_t i = 0; i < kParts; i++) {
        const Part p = static_cast<Part>(i);
        if (!(parts & Bit(p))) continue;
        if (out.size() > 1) out += ',';
        out += JsonString(PartName(p));
    }
    return out + "]";
}

std::string ScreenJson(const ScreenRules& r) {
    return std::string("\"board\":") + Bool(r.board) + ",\"spot\":" + std::to_string(static_cast<int>(r.spot)) +
           ",\"spot_size\":" + std::to_string(r.size);
}

std::string Capitalized(std::string_view text) {
    std::string out(text);
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

}  // namespace

void SetParts(CatalogSong& song, const std::vector<std::pair<std::string, int32_t>>& tiers, int32_t vocal_parts) {
    song.song.parts = 0;
    song.tiers.fill(-1);
    const auto set = [&](Part part, int32_t tier) {
        song.song.parts |= Bit(part);
        song.tiers[static_cast<size_t>(part)] = static_cast<int8_t>(std::clamp(tier, 0, 6));
    };
    for (const auto& [name, tier] : tiers) {
        if (name == "guitar") set(Part::kGuitar, tier);
        else if (name == "bass") set(Part::kBass, tier);
        else if (name == "drum") set(Part::kDrums, tier);
        else if (name == "keys") set(Part::kKeys, tier);
        else if (name == "vocals") {
            set(Part::kVocals, tier);
            if (vocal_parts >= 2) set(Part::kHarm2, tier);
            if (vocal_parts >= 3) set(Part::kHarm3, tier);
        }
    }
}

void Party::SetPin(std::string pin) {
    if (pin == pin_) return;
    pin_ = std::move(pin);
    if (!hosts_.empty()) {
        hosts_.clear();
        Touch();
    }
    misses_.clear();
}

void Party::SetCatalog(std::vector<CatalogSong> songs) {
    catalog_ = std::move(songs);
    by_shortname_.clear();
    catalog_version_++;
    // short rows, not objects: thousands of songs go to every phone
    std::string out = "{\"version\":" + std::to_string(catalog_version_) + ",\"parts\":" + PartsJson(kAllParts) +
                      ",\"songs\":[";
    for (size_t i = 0; i < catalog_.size(); i++) {
        const CatalogSong& s = catalog_[i];
        by_shortname_.emplace(s.song.shortname, i);
        if (i) out += ',';
        out += '[' + JsonString(s.song.shortname) + ',' + JsonString(s.song.title) + ',' +
               JsonString(s.song.artist) + ',' + JsonString(s.genre) + ',' + std::to_string(s.year) + ',' +
               std::to_string(s.song.length_ms / 1000) + ",[";
        for (size_t p = 0; p < kParts; p++) out += (p ? "," : "") + std::to_string(s.tiers[p]);
        out += "]]";
    }
    // FNV-1a of the songs, without the version before them
    uint64_t hash = 0xCBF29CE484222325;
    for (const char c : std::string_view(out).substr(out.find(",\"parts\":"))) hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3;
    catalog_id_ = catalog_.empty() ? std::string() : std::format("{:016x}", hash);
    catalog_json_ = std::make_shared<const std::string>(out + "]}");
}

std::string Party::Login(std::string_view pin, const std::string& client, Clock::time_point now, std::string& token) {
    if (pin_.empty()) return "Set a host PIN first in the game's settings, under Game > Party";
    if (misses_.size() > kMaxMissAddresses) misses_.clear();
    Misses& m = misses_[client];
    if (m.count >= kMaxMisses) {
        if (now - m.last < kMissPause) return "Too many wrong PINs. Try again in 30 seconds";
        m.count = 0;
    }
    if (!Same(pin, pin_)) {
        m.count++;
        m.last = now;
        return "Wrong PIN";
    }
    misses_.erase(client);
    token = control_.NewToken();
    hosts_.push_back(token);
    if (hosts_.size() > kMaxHosts) hosts_.erase(hosts_.begin());
    // host mode: the menus are the host's from here on
    settings_.lock.lock = true;
    asked_host_ = false;
    Touch();
    return {};
}

std::string Party::StartEntry(int entry, Clock::time_point now) {
    const Entry* e = queue_.Get(entry);
    if (!e) return "That song isn't in the queue any more";
    queue_.SetAside(entry, {});
    if (BetweenSongs()) {
        if (const std::string who = PanelsInTheWay(); !who.empty()) return who + " has their menu open. Close it first";
    }
    queue_screen_.reset();
    starting_ = entry;
    starts_++;
    auto_done_ = true;
    auto_running_ = false;
    pilot_.Start(e->song.shortname, now);
    return {};
}

std::string Party::Call(std::string_view body, const std::string& from, int64_t unix_now, Clock::time_point now,
                        bool online) {
    // a phone's ID online is never taken for an address here
    const std::string client = online ? "online:" + from : from;
    const auto parsed = json::Parse(body);
    if (!parsed || !parsed->IsObject()) return "{\"ok\":false,\"error\":\"Send the request as JSON\"}";
    const CallArgs args{*parsed};
    const std::string what = args.Text("do");

    Caller caller;
    const std::string host_token = args.Text("host");
    caller.host = !online && !host_token.empty() && std::ranges::any_of(hosts_, [&](const std::string& t) {
        return Same(host_token, t);
    });
    const Guest* me = queue_.ByToken(args.Text("me"));
    if (me) {
        caller.guest = me->id;
        queue_.SetClient(me->id, client);
    }
    const bool blocked = me && me->blocked;

    std::string error, extra;
    if (what == "state" || what.empty()) {
        // the state is the answer
    } else if (online && (what == "login" || what.starts_with("host_"))) {
        // the server doesn't pass these on either
        error = "Only on the party's own Wi-Fi";
    } else if (what == "login") {
        std::string token;
        error = Login(args.Text("pin"), client, now, token);
        if (error.empty()) {
            caller.host = true;
            extra = ",\"token\":" + JsonString(token);
        }
    } else if (what.starts_with("host_")) {
        if (!caller.host) error = "Sign in as the host first";
        else error = HostCall(std::string_view(what).substr(5), args, now, unix_now);
        if (error.empty()) {
            // the game as it's been asked to be, before it next says
            if (what == "host_logout") {
                std::erase(hosts_, host_token);
                caller.host = false;
                Touch();
            }
        }
    } else if (blocked) {
        error = "The host removed you from the queue";
    } else if (what == "join") {
        if (caller.guest) {
            error = queue_.Rename(caller.guest, args.Text("name"));
        } else {
            int id = 0;
            const std::string token = control_.NewToken();
            error = queue_.Join(args.Text("name"), token, client, id, online && queue_.rules.approve);
            if (error.empty()) {
                caller.guest = id;
                extra = ",\"token\":" + JsonString(token);
            }
        }
    } else if (!caller.guest) {
        error = "Enter your name first";
    } else if (me->waiting) {
        error = "The host has to let you in first";
    } else {
        error = GuestCall(what, args, caller.guest);
    }
    const std::string answer = std::string("{\"ok\":") + (error.empty() ? "true" : "false,\"error\":" + JsonString(error)) + extra;
    if (online) return answer + "}";
    return answer + ",\"state\":" + StateJson(caller, now) + "}";
}

// {"difficulty":{"guitar":"hard"}}, as they'd have it from now on
void Party::SetDifficulties(const CallArgs& args, int guest) {
    const json::Value& chosen = args.v["difficulty"];
    for (size_t i = 0; i < kParts; i++) {
        const Part part = static_cast<Part>(i);
        queue_.SetDifficulty(guest, part, DifficultyFromName(chosen[PartName(part)].Text()));
    }
}

std::string Party::GuestCall(std::string_view what, const CallArgs& args, int guest) {
    if (what == "add") {
        const auto it = by_shortname_.find(args.Text("song"));
        if (it == by_shortname_.end()) return "The game doesn't have that song";
        SetDifficulties(args, guest);
        const std::string error = queue_.Add(guest, catalog_[it->second].song, args.Parts(), false);
        if (error.empty() && !HostIn() && !asked_host_) {
            asked_host_ = true;
            // "http://192.168.1.5:21070/"
            std::string_view at = game_.url;
            if (at.starts_with("http://")) at.remove_prefix(7);
            control_.Announce("A guest asked for a song",
                              at.empty() ? "To start the party, open the web page's address with /host after it"
                                         : "To start the party, open " + std::string(at) + "host",
                              "The Host PIN is in Settings > Game > Party");
        }
        return error;
    }
    if (what == "remove") return queue_.Remove(args.Int("entry"), guest, false);
    if (what == "signup" || what == "leave") {
        const auto part = args.GetPart();
        if (!part) return "No such part";
        if (what == "signup") SetDifficulties(args, guest);
        return what == "signup" ? queue_.SignUp(args.Int("entry"), *part, guest, false)
                                : queue_.Leave(args.Int("entry"), *part, guest, false);
    }
    if (what == "seen_notes") {
        queue_.ClearNotes(guest);
        return {};
    }
    return "Unknown action";
}

std::string Party::HostCall(std::string_view what, const CallArgs& args, Clock::time_point now, int64_t unix_now) {
    const int entry = args.Int("entry");
    if (what == "logout") return {};

    // the queue
    if (what == "add") {
        const auto it = by_shortname_.find(args.Text("song"));
        if (it == by_shortname_.end()) return "The game doesn't have that song";
        SetDifficulties(args, args.Int("guest"));
        return queue_.Add(args.Int("guest"), catalog_[it->second].song, args.Parts(), true);
    }
    if (what == "move") return queue_.Move(entry, args.Int("to"));
    if (what == "unpin") return queue_.Unpin(entry), std::string();
    if (what == "remove") return queue_.Remove(entry, 0, true);
    if (what == "assign") {
        const auto part = args.GetPart();
        if (!part) return "No such part";
        const int guest = args.Int("guest");
        if (guest) SetDifficulties(args, guest);
        return guest ? queue_.SignUp(entry, *part, guest, true) : queue_.Leave(entry, *part, 0, true);
    }
    if (what == "clear") return queue_.Clear(), std::string();
    if (what == "clear_history") return queue_.ClearHistory(), std::string();
    if (what == "new_party" || what == "sign_out_others") {
        // another night's helpers don't run this one
        const std::string mine = args.Text("host");
        std::erase_if(hosts_, [&](const std::string& t) { return t != mine; });
        // last night's link doesn't lead to this one
        if (what == "new_party") queue_.StartOver(), fails_.clear(), room_ = {};
        Touch();
        return {};
    }
    if (what == "put_back") {
        fails_.erase(entry);
        return queue_.SetAside(entry, {}), std::string();
    }
    if (what == "play_again") return queue_.PlayAgain(entry);
    // the host played it without band3 noticing which song it was
    if (what == "mark_played") {
        const std::string error = queue_.Begin(entry, unix_now);
        if (error.empty() && !was_in_song_) queue_.Finish();
        return error;
    }

    // guests
    if (what == "guest_add") {
        int id = 0;
        return queue_.Join(args.Text("name"), {}, {}, id);
    }
    if (what == "guest_accept") return queue_.Accept(args.Int("guest")), std::string();
    // the page online
    if (what == "online") return control_.SetOnline(args.Bool("on")), std::string();
    if (what == "new_code") return NewCode(), std::string();
    if (what == "guest_release") return queue_.Release(args.Int("guest")), std::string();
    if (what == "guest_rename") return queue_.Rename(args.Int("guest"), args.Text("name"));
    if (what == "guest_block") return queue_.SetBlocked(args.Int("guest"), args.Bool("on")), std::string();

    // the rules and the lock, whichever were sent
    if (what == "set") {
        Rules& r = queue_.rules;
        const auto flag = [&](std::string_view key, bool& value) {
            if (args.Has(key)) value = args.Bool(key);
        };
        const auto number = [&](std::string_view key, int& value, int low, int high) {
            if (args.Has(key)) value = std::clamp(args.Int(key, value), low, high);
        };
        flag("open", r.open);
        flag("fair", r.fair);
        flag("repeats", r.repeats);
        flag("approve", r.approve);
        if (!r.approve) queue_.Accept(0);
        number("max_requests", r.max_requests, 0, 99);
        number("max_signups", r.max_signups, 1, 99);
        number("max_players", r.max_players, 1, 4);
        if (args.v["parts"].IsArray()) {
            r.parts = 0;
            for (const Part p : args.Parts()) r.parts |= Bit(p);
        }
        flag("lock", settings_.lock.lock);
        flag("players_pick", settings_.lock.players_pick);
        flag("players_pause", settings_.lock.players_pause);
        flag("players_join", settings_.lock.players_join);
        flag("no_fail", settings_.no_fail);
        flag("keep_playing", settings_.keep_playing);
        if (args.Has("auto_next") && args.Bool("auto_next") && !settings_.auto_next) held_ = false;
        flag("auto_next", settings_.auto_next);
        number("auto_delay", settings_.auto_delay_s, 5, 300);
        number("menu_player", settings_.menu_player, 0, 4);
        number("drop_idle", settings_.drop_idle_s, 0, 300);
        flag("board", settings_.screen.board);
        int spot = static_cast<int>(settings_.screen.spot);
        number("spot", spot, 0, kScreenSpots - 1);
        settings_.screen.spot = static_cast<ScreenSpot>(spot);
        number("spot_size", settings_.screen.size, 0, 2);
        queue_.Touch();
        return {};
    }

    // the game
    if (what == "start") {
        int which = entry;
        if (!which) {
            which = queue_.Next();
            if (!which) return queue_.Size() ? "The songs left couldn't be started. Put one back first" : "The queue is empty";
        } else if (queue_.Order().empty() || queue_.Order().front() != which) {
            const std::string error = queue_.Move(which, 0);
            if (!error.empty()) return error;
        }
        fails_.erase(which);
        if (was_in_song_) return "A song is still playing. This one is up next";
        const std::string error = StartEntry(which, now);
        if (error.empty()) held_ = false, settled_ = true;
        return error;
    }
    if (what == "library") {
        if (was_in_song_) return "A song is still playing";
        auto_done_ = true;
        held_ = BetweenSongs();
        pilot_.Start({}, now);
        return {};
    }
    if (what == "queue_screen") {
        if (!BetweenSongs()) return "Open the song list first";
        queue_screen_ = args.Bool("on");
        menus_used_.reset();
        // the next song starts by itself again, after the whole wait
        if (*queue_screen_) auto_done_ = held_ = false, settled_ = true;
        auto_since_.reset();
        return {};
    }
    if (what == "stop") {
        auto_done_ = held_ = true;
        pilot_.Cancel();
        return {};
    }
    if (what == "press") {
        const auto button = RemoteButton(args.Text("button"));
        if (!button) return "No such button";
        // the host has taken over, and needs to see the menus
        menus_used_ = now;
        auto_done_ = true;
        if (BetweenSongs() || game_.screen == "part_difficulty_screen") held_ = true;
        pilot_.Cancel();
        return control_.Press(args.Int("player", settings_.menu_player), *button) ? std::string() : "That player's controller isn't connected";
    }
    // a player's place in the band, wherever the game is
    if (what == "player_join" || what == "player_leave") {
        const int player = args.Int("player");
        if (player < 1 || player > static_cast<int>(Remote::kPlayers)) return "No such player";
        const BandPlace& place = game_.band[static_cast<size_t>(player - 1)].place;
        if (what == "player_leave") {
            if (!place.joined) return "They aren't in the band";
            if (std::ranges::count_if(game_.band, [](const BandMember& m) { return m.place.joined; }) <= 1) {
                return "They're the only one in the band. Have someone else join first";
            }
            control_.Leave(player);
            return {};
        }
        if (place.joined) return "They're already in the band";
        return control_.Press(player, *RemoteButton("start")) ? std::string() : "That player's controller isn't connected";
    }
    if (what == "pause") {
        if (!was_in_song_) return "No song is playing";
        control_.Pause();
        game_.paused = true;  // it will be, once Start has been pressed
        return {};
    }
    if (what == "resume") {
        if (!was_in_song_) return "No song is playing";
        control_.Resume();
        game_.paused = false;
        return {};
    }
    if (what == "volume") {
        game_.volume = std::clamp(args.Int("percent", 100), 0, 100);
        control_.SetVolume(game_.volume);
        return {};
    }
    if (what == "mute") {
        game_.muted = args.Bool("on");
        control_.SetMuted(game_.muted);
        return {};
    }
    if (what == "venue") {
        if (!control_.SetVenue(args.Text("venue"))) return "No such venue";
        game_.venue = args.Text("venue");
        return {};
    }
    if (what == "announce") {
        const std::string text = Queue::CleanName(args.Text("text"), 160);
        if (text.empty()) return "Enter a message first";
        control_.Announce("From the host", text, {});
        return {};
    }
    return "Unknown action";
}

// ---- following the game

std::string Party::Lineup(const Entry& entry) const {
    std::string out;
    for (size_t i = 0; i < kParts; i++) {
        const Guest* g = queue_.Find(entry.slots[i].guest);
        if (!g) continue;
        if (!out.empty()) out += "   ";
        const Part p = static_cast<Part>(i);
        out += (p == Part::kHarm2 || p == Part::kHarm3 ? std::string("Harmony") : Capitalized(PartName(p))) + ": " + g->name;
        // a space that a line isn't broken at
        if (const auto d = DifficultyName(entry.slots[i].difficulty); !d.empty()) out += "\xC2\xA0(" + Capitalized(d) + ")";
    }
    return out;
}

bool Party::Soon() const {
    constexpr int32_t kSoonMs = 60000;
    // not for a song too short to have a before
    return was_in_song_ && game_.position_ms > kSoonMs / 2 && game_.length_ms > 0 &&
           game_.length_ms - game_.position_ms < kSoonMs;
}

int Party::Up() const {
    if (starting_ && !was_in_song_ && (pilot_.Busy() || game_.screen == "part_difficulty_screen")) {
        return queue_.Get(starting_) ? starting_ : 0;
    }
    if (!Soon() && (was_in_song_ || !results_since_ || !Autopilot::AfterSong(named_screen_))) return 0;
    return queue_.Next();
}

bool Party::QueuedSong() const {
    if (queue_.Current()) return true;
    return queue_.Get(starting_) && (pilot_.Busy() || named_screen_ != "song_select_screen");
}

BandNames Party::Names() const {
    BandNames names;
    const Entry* entry = queue_.Current() ? &*queue_.Current() : nullptr;
    // back at the song list with it not being started, it was called off
    if (!entry && (pilot_.Busy() || named_screen_ != "song_select_screen")) entry = queue_.Get(starting_);
    if (!entry) return names;
    for (size_t i = 0; i < kParts; i++) {
        const Guest* g = queue_.Find(entry->slots[i].guest);
        if (!g) continue;
        // the lead and the harmonies are one player to the game
        std::string& name = names[std::min(i, names.size() - 1)];
        name += (name.empty() ? "" : ", ") + g->name;
    }
    return names;
}

BandPicks Party::Picks() const {
    const Entry* entry = queue_.Get(starting_);
    if (!entry || was_in_song_ || game_.screen != "part_difficulty_screen") return {};
    return PickParts(*entry, game_.band, pad_guests_);
}

std::optional<int> Party::Singer() const {
    const Entry* entry = queue_.Get(starting_);
    return entry && !was_in_song_ ? VocalsSignUp(*entry) : std::nullopt;
}

void Party::Follow(int64_t unix_now, Clock::time_point now) {
    const bool results = Autopilot::AfterSong(game_.screen);
    const bool choosing = named_screen_ == "part_difficulty_screen";
    if (!game_.screen.empty()) named_screen_ = game_.screen;
    const bool in_song = game_.in_game && !results && game_.screen != "song_select_screen" && !game_.shortname.empty();

    if (in_song && !was_in_song_) {
        const auto& current = queue_.Current();
        // a restart is the same song again; else the one the host started, or
        // the first in the queue with this song, however it was picked
        if (!current || current->song.shortname != game_.shortname) {
            const Entry* started = queue_.Get(starting_);
            const int entry = started && started->song.shortname == game_.shortname ? starting_
                                                                                     : queue_.FindSong(game_.shortname);
            if (entry) queue_.Begin(entry, unix_now);
            else queue_.Finish();
        }
        fails_.erase(starting_);
        starting_ = 0;
        held_ = false;
        queue_screen_.reset();
        pilot_.Cancel();
    }
    // Backed out of before it began. Someone had a reason: don't start it again
    // at once.
    if (!in_song && choosing && game_.screen == "song_select_screen" && queue_.Get(starting_) && !pilot_.Busy()) {
        held_ = true;
    }
    // over once the game is back at its song list or the main menu: until
    // then it could be a restart
    if (!in_song && queue_.Current() &&
        (game_.screen == "song_select_screen" || game_.screen.starts_with("main_hub"))) {
        queue_.Finish();
    }

    if (game_.screen != last_screen_) {
        const Entry* next = queue_.Get(queue_.Next());
        if (next && game_.screen == "coop_endgame_screen") {
            control_.Announce("Up next: " + next->song.title, next->song.artist, Lineup(*next));
        }
        const Entry* started = queue_.Get(starting_);
        if (started && game_.screen == "part_difficulty_screen") {
            const std::string lineup = Lineup(*started);
            control_.Announce(started->song.title, lineup.empty() ? "Grab an instrument" : lineup, {});
        }
        last_screen_ = game_.screen;
    }

    if (in_song && queue_.Current()) NotePadGuests(*queue_.Current(), game_.band, pad_guests_);
    if (in_song) results_since_.reset();
    else if (results && !results_since_) results_since_ = now;
    Settle(in_song);
    if (!in_song && game_.screen == "part_difficulty_screen" && queue_.Get(starting_)) {
        if (!parts_since_) parts_since_ = now;
        DropIdle(now);
    } else {
        parts_since_.reset();
        warned_ = dropped_ = {};
    }
    AutoStart(in_song, results || game_.screen == "song_select_screen", now);
    was_in_song_ = in_song;
    if (!Soon()) {
        said_soon_ = false;
    } else if (!said_soon_) {
        said_soon_ = true;
        const Entry* next = queue_.Get(queue_.Next());
        const std::string lineup = next ? Lineup(*next) : std::string();
        // while the corner's off: it says the same
        if (!lineup.empty() && settings_.screen.spot == ScreenSpot::kOff) {
            control_.Announce("Get ready: " + next->song.title, lineup, {});
        }
    }
}

void Party::Settle(bool in_song) {
    // so that a request doesn't take the menus from someone in the middle of them
    constexpr double kQuiet = 3;
    if (!HostIn() || !(queue_.Next() || (in_song && queue_.Current()))) {
        settled_ = false;
        return;
    }
    const bool menus = !in_song && !Autopilot::AfterSong(named_screen_) && named_screen_ != "part_difficulty_screen";
    if (!menus || game_.idle_s >= kQuiet) settled_ = true;
}

void Party::DropIdle(Clock::time_point now) {
    constexpr double kWarnBefore = 10, kFirst = 5;
    if (!settings_.drop_idle_s) return;
    const double here = std::chrono::duration<double>(now - *parts_since_).count();
    if (std::ranges::none_of(game_.band, [](const BandMember& m) { return m.place.joined && m.ready; })) return;
    for (size_t i = 0; i < game_.band.size(); i++) {
        const BandMember& m = game_.band[i];
        if (!m.place.known || !m.place.joined || m.ready || dropped_[i]) continue;
        const double idle = std::min(here, m.idle_s);
        if (idle < kFirst) warned_[i] = false;
        if (idle >= settings_.drop_idle_s) {
            dropped_[i] = true;
            control_.Leave(static_cast<int>(i) + 1);
        } else if (idle >= settings_.drop_idle_s - kWarnBefore && idle >= kFirst && !warned_[i]) {
            warned_[i] = true;
            control_.Announce("Player " + std::to_string(i + 1) + ": choose a part", "Or the song starts without you", {});
        }
    }
}

void Party::NoteFailure(int entry) {
    // twice, as a list being rebuilt can hide a song for a moment
    constexpr int kTries = 2;
    const Entry* e = queue_.Get(entry);
    if (!e || !pilot_.SongsFault() || ++fails_[entry] < kTries) return;
    fails_.erase(entry);
    const std::string why = pilot_.Message(), title = e->song.title;
    // the failure is dealt with: the queue screen comes back
    pilot_.Cancel();
    starting_ = 0;
    queue_.SetAside(entry, why);
    control_.Announce("Skipped " + title, why, {});
}

void Party::AutoStart(bool in_song, bool between_songs, Clock::time_point now) {
    if (auto_running_ && !pilot_.Busy()) {
        auto_running_ = false;
        // such as with no controller on yet: again after another wait
        if (pilot_.Failed()) {
            auto_done_ = false;
            auto_since_ = now;
            NoteFailure(starting_);
        }
    }
    // a screen has no name on the way to the next
    if (in_song || (!between_songs && !game_.screen.empty())) {
        auto_since_.reset();
        auto_done_ = false;
        return;
    }
    const int next = queue_.Next();
    // with the queue screen taken down, the menus are being used
    if (!next || !settled_ || held_ || queue_screen_ == false) {
        auto_since_.reset();
        return;
    }
    if (!auto_since_) auto_since_ = now;
    if (!settings_.auto_next || auto_done_ || pilot_.Busy() ||
        now - *auto_since_ < std::chrono::seconds(settings_.auto_delay_s) || !PanelsInTheWay().empty()) {
        return;
    }
    StartEntry(next, now);
    auto_running_ = true;
}

void Party::Tick(const GameView& game, Autopilot::Game& pilot, int64_t unix_now, Clock::time_point now) {
    game_ = game;
    // While a song loads, the game's clock still has where its preview got to,
    // which can be near the end. It counts from when it's been at the start.
    constexpr int32_t kStartMs = 10000;
    if (!was_in_song_) clock_started_ = false;
    if (game_.in_game && game_.position_ms >= 0 && game_.position_ms < kStartMs) clock_started_ = true;
    if (!clock_started_) game_.position_ms = -1;
    Follow(unix_now, now);
    // the song it was starting has gone from the queue
    if (pilot_.Busy() && !pilot_.Song().empty() && !queue_.Get(starting_)) {
        pilot_.Cancel("The song was removed from the queue");
    }
    pilot_.Tick({game_.screen, game_.in_game}, pilot, now);
}

bool Party::BetweenSongs() const {
    return !was_in_song_ && (named_screen_ == "song_select_screen" || (results_since_ && Autopilot::AfterSong(named_screen_)));
}

std::string Party::PanelsInTheWay() const {
    std::string out;
    for (size_t i = 0; i < game_.band.size(); i++) {
        const BandPlace& place = game_.band[i].place;
        if (!place.known || !place.joined || (settings_.menu_player && settings_.menu_player != static_cast<int>(i) + 1)) continue;
        // someone else can press it (party_band.h's PressingPads)
        if (!place.menu) return {};
        out += (out.empty() ? "Player " : ", player ") + std::to_string(i + 1);
    }
    return out;
}

ScreenKind Party::Showing(Clock::time_point now, bool aside) const {
    const auto seconds = [&](Clock::time_point from) { return std::chrono::duration<double>(now - from).count(); };
    ScreenNow s;
    s.screen = named_screen_;
    s.in_song = was_in_song_;
    s.results = !was_in_song_ && results_since_ && Autopilot::AfterSong(named_screen_);
    s.locked = settings_.lock.lock && settled_;
    s.queued = settled_ && queue_.Next();
    s.forced = queue_screen_;
    s.failed = pilot_.Failed();
    if (results_since_) s.results_s = seconds(*results_since_);
    if (aside && menus_used_) s.since_menus_s = seconds(*menus_used_);
    return WhatToShow(s, settings_.screen);
}

LockRules Party::Lock(Clock::time_point now) const {
    LockRules rules = settings_.lock;
    if (Showing(now, false) == ScreenKind::kBoard) {
        rules.lock = rules.queue_screen = true;
    } else if (queue_screen_ == false || !settled_) {
        rules.lock = false;
    }
    return rules;
}

ScreenInfo Party::Screen(Clock::time_point now) const {
    ScreenInfo out;
    out.kind = Showing(now);
    out.spot = settings_.screen.spot;
    out.size = settings_.screen.size;
    if (out.kind == ScreenKind::kNone) return out;
    out.soon = Soon();
    const LockRules lock = Lock(now);
    out.can_join = lock.lock && lock.players_join;
    out.over_scene = named_screen_ == "song_select_screen";
    for (const BandMember& m : game_.band) {
        if (m.slot >= 0 && m.slot < static_cast<int>(out.panel_tops.size())) out.panel_tops[static_cast<size_t>(m.slot)] = m.panel_top;
    }
    constexpr size_t kShown = 6;
    std::vector<int> order = queue_.Order();
    std::erase_if(order, [&](int id) { return !queue_.Get(id)->aside.empty(); });
    // on its way in, it isn't what comes after
    if (out.kind == ScreenKind::kCorner && !was_in_song_) std::erase(order, starting_);
    out.held = held_ && !order.empty() && !was_in_song_;
    if (!order.empty() && !was_in_song_) {
        if (pilot_.Busy() && !pilot_.Song().empty()) {
            out.starts_s = 0;
        } else if (settings_.auto_next && !auto_done_ && auto_since_) {
            const std::chrono::duration<double> left = *auto_since_ + std::chrono::seconds(settings_.auto_delay_s) - now;
            out.starts_s = std::max(0, static_cast<int>(std::ceil(left.count())));
            if (*out.starts_s == 0) out.waiting_for = PanelsInTheWay();
        }
    }
    // as the phones' waits() has it (web/party.js)
    constexpr int kBetweenS = 60, kUnknownS = 210;
    int wait_s = out.starts_s.value_or(0);
    for (size_t n = 0; n < order.size() && n < kShown; n++) {
        const Entry& e = *queue_.Get(order[n]);
        ScreenSong song{e.song.title, e.song.artist, {}, {}};
        for (size_t i = 0; i < kParts; i++) {
            const Part p = static_cast<Part>(i);
            if (const Guest* g = queue_.Find(e.slots[i].guest)) {
                song.players.push_back({IsVocals(p) && p != Part::kVocals ? "Harmony" : Capitalized(PartName(p)), g->name,
                                        Capitalized(DifficultyName(e.slots[i].difficulty))});
            } else if (p <= Part::kVocals && (e.song.parts & queue_.rules.parts & Bit(p))) {
                song.free += (song.free.empty() ? "" : ", ") + std::string(PartName(p));
            }
        }
        // no room for anyone on what's left
        const auto band = std::ranges::count_if(e.slots.begin(), e.slots.begin() + 4, [](const Slot& x) { return x.guest != 0; }) +
                          (e.slots[4].guest || e.slots[5].guest || e.slots[6].guest ? 1 : 0);
        if (band >= queue_.rules.max_players) song.free.clear();
        song.wait_s = wait_s;
        song.shortname = e.song.shortname;
        wait_s += (e.song.length_ms > 0 ? e.song.length_ms / 1000 : kUnknownS) + kBetweenS;
        out.next.push_back(std::move(song));
    }
    out.more = static_cast<int>(order.size() - out.next.size());
    return out;
}

// ---- the state the pages draw

std::string Party::EntryState(const Entry& e, const std::array<bool, kParts>* yields) const {
    const auto name = [&](int guest) {
        const Guest* g = queue_.Find(guest);
        return g ? g->name : std::string("Host");
    };
    std::string out = "{\"id\":" + std::to_string(e.id) + ",\"song\":" + JsonString(e.song.shortname) +
                      ",\"title\":" + JsonString(e.song.title) + ",\"artist\":" + JsonString(e.song.artist) +
                      ",\"length_ms\":" + std::to_string(e.song.length_ms) + ",\"by\":" + std::to_string(e.by) +
                      ",\"by_name\":" + JsonString(name(e.by)) + ",\"pinned\":" + Bool(queue_.Pinned(e.id)) +
                      ",\"moved\":" + Bool(e.moved) + ",\"aside\":" + JsonString(e.aside) +
                      ",\"played_at\":" + std::to_string(e.played_at) + ",\"slots\":[";
    bool first = true;
    for (size_t i = 0; i < kParts; i++) {
        const Part p = static_cast<Part>(i);
        const Slot& s = e.slots[i];
        // an instrument there isn't tonight only shows with someone on it
        if (!(e.song.parts & Bit(p)) || (!(queue_.rules.parts & Bit(p)) && !s.guest)) continue;
        if (!first) out += ',';
        first = false;
        out += "{\"part\":" + JsonString(PartName(p));
        if (s.guest) {
            out += ",\"guest\":" + std::to_string(s.guest) + ",\"name\":" + JsonString(name(s.guest));
            if (s.difficulty != kNoDifficulty) out += ",\"difficulty\":" + JsonString(DifficultyName(s.difficulty));
            if (yields && (*yields)[i]) out += ",\"yields\":true";
        }
        out += "}";
    }
    return out + "]}";
}

std::string Party::MeJson(const Guest& me) const {
    std::string out = "{\"id\":" + std::to_string(me.id) + ",\"name\":" + JsonString(me.name) +
                      ",\"blocked\":" + Bool(me.blocked) + ",\"waiting\":" + Bool(me.waiting) +
                      ",\"played\":" + std::to_string(me.played) + ",\"notes\":[";
    for (size_t i = 0; i < me.notes.size(); i++) out += (i ? "," : "") + JsonString(me.notes[i]);
    out += "],\"difficulty\":{";
    bool first = true;
    for (size_t i = 0; i < kParts; i++) {
        if (me.difficulty[i] == kNoDifficulty) continue;
        out += (first ? "" : ",") + JsonString(PartName(static_cast<Part>(i))) + ":" +
               JsonString(DifficultyName(me.difficulty[i]));
        first = false;
    }
    return out + "}}";
}

std::string Party::CommonJson(const GameView& game, const std::vector<int>& order,
                              const std::vector<std::array<bool, kParts>>* yields, size_t shown) const {
    const Rules& r = queue_.rules;
    std::string out = std::string("\"rules\":{\"open\":") + Bool(r.open) + ",\"fair\":" + Bool(r.fair) +
           ",\"max_requests\":" + std::to_string(r.max_requests) + ",\"max_signups\":" + std::to_string(r.max_signups) +
           ",\"repeats\":" + Bool(r.repeats) + ",\"max_players\":" + std::to_string(r.max_players) +
           ",\"parts\":" + PartsJson(r.parts) + "}";

    out += ",\"game\":{\"screen\":" + JsonString(game.screen) + ",\"in_song\":" + Bool(was_in_song_) +
           ",\"paused\":" + Bool(game.paused) + ",\"song\":" + JsonString(was_in_song_ ? game.shortname : "") +
           ",\"title\":" + JsonString(was_in_song_ ? game.title : "") +
           ",\"artist\":" + JsonString(was_in_song_ ? game.artist : "") +
           ",\"position_ms\":" + std::to_string(was_in_song_ ? game.position_ms : -1) +
           ",\"length_ms\":" + std::to_string(was_in_song_ ? game.length_ms : 0) +
           ",\"score\":" + std::to_string(game.score) + ",\"url\":" + JsonString(GuestUrl()) + "}";

    out += ",\"up\":" + std::to_string(Up()) + ",\"can_join\":" + Bool(settings_.lock.lock && settings_.lock.players_join);
    out += ",\"current\":" + (queue_.Current() ? EntryState(*queue_.Current(), nullptr) : std::string("null"));
    out += ",\"queue\":[";
    for (size_t i = 0; i < order.size(); i++) {
        out += (i ? "," : "") + EntryState(*queue_.Get(order[i]), yields ? &(*yields)[i] : nullptr);
    }
    out += "],\"history\":[";
    const auto& history = queue_.History();
    for (size_t i = 0; i < std::min(history.size(), shown); i++) out += (i ? "," : "") + EntryState(history[i], nullptr);
    return out + "]";
}

// how many songs played a guest's page lists
constexpr size_t kGuestHistory = 20;

std::string Party::StateJson(const Caller& caller, Clock::time_point now) const {
    const Guest* me = queue_.Find(caller.guest);
    const std::vector<int> order = queue_.Order();
    const auto yields = queue_.Yielding(caller.guest, order);
    std::string out = std::string("{\"host\":") + Bool(caller.host) + ",\"host_in\":" + Bool(HostIn()) +
                      ",\"catalog\":" + std::to_string(catalog_version_) + ",\"me\":" + (me ? MeJson(*me) : "null") + "," +
                      CommonJson(game_, order, &yields, caller.host ? Queue::kMaxHistory : kGuestHistory);

    if (caller.host) {
        out += std::string(",\"online\":{\"on\":") + Bool(online_.on) + ",\"connected\":" + Bool(online_.connected) +
               ",\"phones\":" + std::to_string(online_.phones) + ",\"url\":" + JsonString(online_.url) +
               ",\"problem\":" + JsonString(online_.problem) + ",\"approve\":" + Bool(queue_.rules.approve) + "}";
        out += std::string(",\"queue_screen\":") + Bool(Showing(now, false) == ScreenKind::kBoard) + ",\"between_songs\":" + Bool(BetweenSongs()) +
               ",\"locked\":" + Bool(Lock(now).lock) + ",\"held\":" + Bool(held_) +
               ",\"hosts\":" + std::to_string(hosts_.size());
        out += std::string(",\"settings\":{\"lock\":") + Bool(settings_.lock.lock) +
               ",\"players_pick\":" + Bool(settings_.lock.players_pick) +
               ",\"players_pause\":" + Bool(settings_.lock.players_pause) +
               ",\"players_join\":" + Bool(settings_.lock.players_join) + ",\"no_fail\":" + Bool(settings_.no_fail) +
               ",\"keep_playing\":" + Bool(settings_.keep_playing) + ",\"auto_next\":" + Bool(settings_.auto_next) +
               ",\"auto_delay\":" + std::to_string(settings_.auto_delay_s) +
               ",\"menu_player\":" + std::to_string(settings_.menu_player) +
               ",\"drop_idle\":" + std::to_string(settings_.drop_idle_s) + "," + ScreenJson(settings_.screen) +
               ",\"volume\":" + std::to_string(game_.volume) + ",\"muted\":" + Bool(game_.muted) +
               ",\"venue\":" + JsonString(game_.venue) + ",\"venues\":[";
        for (size_t i = 0; i < game_.venues.size(); i++) out += (i ? "," : "") + JsonString(game_.venues[i]);
        out += "]}";
        out += std::string(",\"pilot\":{\"busy\":") + Bool(pilot_.Busy()) + ",\"failed\":" + Bool(pilot_.Failed()) +
               ",\"entry\":" + std::to_string(pilot_.Busy() ? starting_ : 0) +
               ",\"message\":" + JsonString(pilot_.Message()) + "}";
        out += ",\"controllers\":[";
        for (size_t i = 0; i < game_.controllers.size(); i++) out += std::string(i ? "," : "") + Bool(game_.controllers[i]);
        out += "],\"band\":[";
        for (size_t i = 0; i < game_.band.size(); i++) {
            const BandMember& m = game_.band[i];
            static constexpr std::string_view kControllers[] = {"drums", "guitar", "vocals", "keys", "pro guitar"};
            static constexpr std::string_view kTracks[] = {"drums", "guitar", "bass", "vocals", "keys",
                                                           "pro keys", "pro guitar", "pro guitar", "pro bass", "pro bass"};
            const auto named = [](auto& names, int at) {
                return at >= 0 && at < static_cast<int>(std::size(names)) ? names[at] : std::string_view();
            };
            out += std::string(i ? "," : "") + "{\"connected\":" + Bool(game_.controllers[i]) +
                   ",\"joined\":" + Bool(m.place.joined) + ",\"choosing\":" + Bool(m.place.choosing) +
                   ",\"instrument\":" + JsonString(named(kControllers, m.controller)) +
                   ",\"part\":" + JsonString(named(kTracks, m.track)) + "}";
        }
        out += "],\"guests\":[";
        const auto& guests = queue_.Guests();
        for (size_t i = 0; i < guests.size(); i++) {
            const Guest& g = guests[i];
            // two names from one phone may be one person with two places
            std::string shares;
            for (const Guest& other : guests) {
                if (shares.empty() && other.id != g.id && !g.client.empty() && other.client == g.client) shares = other.name;
            }
            if (i) out += ',';
            out += "{\"id\":" + std::to_string(g.id) + ",\"name\":" + JsonString(g.name) +
                   ",\"played\":" + std::to_string(g.played) + ",\"blocked\":" + Bool(g.blocked) +
                   ",\"waiting\":" + Bool(g.waiting) + ",\"online\":" + Bool(g.client.starts_with("online:")) +
                   ",\"phone\":" + Bool(!g.token.empty()) + ",\"shares\":" + JsonString(shares) + "}";
        }
        out += "]";
    }
    return out + "}";
}

// ---- the guests' page online

void Party::NewCode() {
    // five bits of each byte: none of these looks like another
    static constexpr std::string_view kLetters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    const std::string random = control_.NewToken();
    const auto nibble = [&](size_t i) {
        const char c = i < random.size() ? random[i] : '0';
        return static_cast<unsigned>(c >= 'a' ? c - 'a' + 10 : c - '0') & 15u;
    };
    room_.code.clear();
    for (size_t i = 0; i < 8; i++) room_.code += kLetters[(nibble(2 * i) << 4 | nibble(2 * i + 1)) & 31u];
    if (room_.secret.empty()) room_.secret = control_.NewToken();
    Touch();
}

OnlineState Party::Online() {
    if (room_.code.empty()) NewCode();
    OnlineState out;
    out.room = room_;
    out.position_ms = was_in_song_ ? game_.position_ms : -1;
    out.moving = was_in_song_ && !game_.paused && game_.position_ms >= 0;
    out.revision = Revision();
    out.songs = catalog_id_;
    // a phone here, for when the internet goes
    const std::string head = std::string("{\"host_in\":") + Bool(HostIn()) + ",\"catalog\":" + JsonString(catalog_id_) +
                             ",\"local\":" + JsonString(game_.url) + ",";
    const std::vector<int> order = queue_.Order();
    GameView game = game_;
    game.score = 0;
    out.shared = head + CommonJson(game, order, nullptr, kGuestHistory) + "}";
    game.position_ms = game.position_ms < 0 ? -1 : 0;
    out.key = head + CommonJson(game, order, nullptr, kGuestHistory) + "}";
    return out;
}

std::vector<std::pair<std::string, std::string>> Party::OnlineGuests() const {
    std::vector<std::pair<std::string, std::string>> out;
    const std::vector<int> order = queue_.Order();
    for (const Guest& g : queue_.Guests()) {
        if (g.token.empty()) continue;
        std::string mine = "{\"me\":" + MeJson(g) + ",\"yields\":[";
        const auto yields = queue_.Yielding(g.id, order);
        bool first = true;
        for (size_t i = 0; i < order.size(); i++) {
            for (size_t p = 0; p < kParts; p++) {
                if (!yields[i][p]) continue;
                mine += (first ? "[" : ",[") + std::to_string(order[i]) + "," + JsonString(PartName(static_cast<Part>(p))) + "]";
                first = false;
            }
        }
        out.emplace_back(g.token, mine + "]}");
    }
    return out;
}

// ---- saved between runs

std::string Party::Save() const {
    std::string out = "{\"queue\":" + queue_.ToJson() + ",\"settings\":{\"lock\":" + Bool(settings_.lock.lock) +
                      ",\"players_pick\":" + Bool(settings_.lock.players_pick) +
                      ",\"players_pause\":" + Bool(settings_.lock.players_pause) +
               ",\"players_join\":" + Bool(settings_.lock.players_join) + ",\"no_fail\":" + Bool(settings_.no_fail) +
               ",\"keep_playing\":" + Bool(settings_.keep_playing) +
                      ",\"auto_next\":" + Bool(settings_.auto_next) +
                      ",\"auto_delay\":" + std::to_string(settings_.auto_delay_s) +
                      ",\"menu_player\":" + std::to_string(settings_.menu_player) +
                      ",\"drop_idle\":" + std::to_string(settings_.drop_idle_s) + "," + ScreenJson(settings_.screen) + "},\"pin\":" + JsonString(pin_) +
                      ",\"hosts\":[";
    for (size_t i = 0; i < hosts_.size(); i++) out += (i ? "," : "") + JsonString(hosts_[i]);
    return out + "],\"online\":{\"code\":" + JsonString(room_.code) + ",\"secret\":" + JsonString(room_.secret) + "}}";
}

bool Party::Load(std::string_view text, bool same_party) {
    const auto v = json::Parse(text);
    if (!v) return false;
    // the queue's own reader takes text: cut its object out of ours, where
    // Save put it, between the first key and the second
    constexpr std::string_view kFrom = "{\"queue\":";
    const size_t to = text.rfind(",\"settings\":{\"lock\":");
    if (!text.starts_with(kFrom) || to == std::string_view::npos) return false;
    if (!queue_.FromJson(text.substr(kFrom.size(), to - kFrom.size()))) return false;
    const json::Value& s = (*v)["settings"];
    settings_.lock.lock = same_party && s["lock"].Bool();
    settings_.lock.players_pick = s["players_pick"].Bool(true);
    settings_.lock.players_pause = s["players_pause"].Bool();
    settings_.lock.players_join = s["players_join"].Bool(true);
    settings_.no_fail = s["no_fail"].Bool(true);
    settings_.keep_playing = s["keep_playing"].Bool(true);
    settings_.auto_next = s["auto_next"].Bool(true);
    settings_.auto_delay_s = std::clamp(static_cast<int>(s["auto_delay"].Number(20)), 5, 300);
    settings_.menu_player = std::clamp(static_cast<int>(s["menu_player"].Number(0)), 0, 4);
    settings_.drop_idle_s = std::clamp(static_cast<int>(s["drop_idle"].Number(30)), 0, 300);
    settings_.screen.board = s["board"].Bool(true);
    settings_.screen.spot = static_cast<ScreenSpot>(
        std::clamp(static_cast<int>(s["spot"].Number(1)), 0, kScreenSpots - 1));
    settings_.screen.size = std::clamp(static_cast<int>(s["spot_size"].Number(1)), 0, 2);
    if (!same_party) queue_.StartOver();
    room_ = {};
    if (same_party) room_ = {(*v)["online"]["code"].Text(), (*v)["online"]["secret"].Text()};
    if (room_.code.size() != 8 || room_.secret.empty()) room_ = {};
    pin_ = (*v)["pin"].Text();
    hosts_.clear();
    // another night's hosts sign in again
    for (const json::Value& h : (*v)["hosts"].Items()) {
        if (!same_party) break;
        if (!h.Text().empty() && hosts_.size() < kMaxHosts) hosts_.push_back(h.Text());
    }
    return true;
}

}  // namespace band3::party_queue
