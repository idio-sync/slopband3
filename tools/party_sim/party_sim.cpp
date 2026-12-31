// The party queue (src/Party) without the game, for tools/party_preview.py: the
// real queue, autopilot and menu lock over a pretend game that goes from its
// song list to choosing parts to a short song to its results, as RB3 does.
// One line of JSON in, one out:
//   {"client":"192.168.1.5","body":"{...}"}  a POST /party/api, answered with its reply
//   {"songs":true}                           /party/songs' reply
//   {"qr":"http://..."}                      {"svg":"..."}
//   {"tick":true}                            lets time pass; answers {}
// The arguments: how long a song and its results are, in seconds (60 and 10),
// and for the guests' page online, a band3-party's address and its key.

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include "src/Net/http_request.h"
#include "src/Net/json.h"
#include "src/Net/song_pick_qr_model.h"
#include "src/Net/web_client.h"
#include "src/Party/party_api.h"
#include "src/Party/party_relay.h"

using namespace band3;
using namespace band3::party_queue;
using Clock = std::chrono::steady_clock;

namespace {

struct SongRow {
    const char *shortname, *title, *artist, *genre;
    int year, seconds, vocals;
    int guitar, bass, drums, keys, voice;
};
// made up, so no one's songs are in here
constexpr SongRow kSongs[] = {
    {"papertigers", "Paper Tigers", "The Late Fees", "Alternative", 2004, 201, 1, 3, 2, 4, -1, 2},
    {"nightferry", "Night Ferry", "Marlow & the Tides", "Classic Rock", 1978, 344, 3, 4, 3, 3, 5, 4},
    {"overclocked", "Overclocked", "Static Parade", "Metal", 2009, 288, 1, 6, 5, 6, -1, 5},
    {"sundaydriver", "Sunday Driver", "June Halloway", "Pop-Rock", 1999, 187, 2, 1, 1, 1, 2, 1},
    {"cassettelove", "Cassette Love", "Neon Orchard", "New Wave", 1984, 233, 3, 2, 3, 2, 4, 2},
    {"brickbybrick", "Brick by Brick", "Union Yard", "Punk", 1981, 142, 1, 3, 3, 5, -1, 2},
    {"velvethour", "Velvet Hour", "Odessa Quartet", "Pop-Rock", 2006, 256, 3, 2, 2, 2, 3, 6},
    {"gravelroad", "Gravel Road", "Hank Dillard", "Country", 1992, 219, 2, 2, 1, 1, 1, 3},
    {"zerosum", "Zero Sum", "Static Parade", "Metal", 2011, 412, 1, 6, 6, 6, 6, 4},
    {"kitestring", "Kite String", "Small Weather", "Indie Rock", 2010, 205, 2, 2, 2, 2, 2, 2},
    {"lastcallbaby", "Last Call, Baby", "The Late Fees", "Alternative", 2007, 178, 2, 2, 3, 3, -1, 3},
    {"instrumental", "Interval No. 9", "Odessa Quartet", "Prog", 1974, 530, 0, 6, 6, 6, 5, -1},
};

class PretendGame final : public Party::Control, public Autopilot::Game {
public:
    PretendGame(double song_s, double results_s) : song_s_(song_s), results_s_(results_s) {}

    bool Press(int player, uint16_t buttons) override {
        if (player > 3) return false;  // three controllers
        if (buttons == *RemoteButton("start") && player > 0) joined_[static_cast<size_t>(player - 1)] = true;
        if (buttons == *RemoteButton("green")) Green();
        if (buttons == *RemoteButton("red") && screen_ == "part_difficulty_screen") Go("song_select_screen");
        return true;
    }
    void Leave(int player) override { joined_[static_cast<size_t>(player - 1)] = false; }
    void Pause() override { paused_ = true; }
    void Resume() override { paused_ = false; }
    void SetVolume(int percent) override { volume_ = percent; }
    void SetOnline(bool on) override { online = on; }
    std::atomic<bool> online{true};
    void SetMuted(bool muted) override { muted_ = muted; }
    bool SetVenue(const std::string& venue) override { return venue_ = venue, true; }
    std::string NewToken() override {
        static constexpr char kHex[] = "0123456789abcdef";
        std::random_device random;
        std::string out;
        for (int i = 0; i < 32; i++) out += kHex[random() & 15];
        return out;
    }
    void Announce(const std::string& title, const std::string& line, const std::string& detail) override {
        std::cerr << "[banner] " << title << " | " << line << " | " << detail << "\n";
    }
    void OpenLibrary() override { Go("song_select_screen"); }
    Select SelectSong(const std::string& shortname) override {
        if (screen_ != "song_select_screen") return Select::kNotInLibrary;
        for (const SongRow& s : kSongs) {
            if (shortname == s.shortname) return highlighted_ = &s, Select::kHighlighted;
        }
        return Select::kUnknownSong;
    }
    bool PressGreen() override { return Press(1, *RemoteButton("green")); }

    void Pass(double seconds) {
        in_screen_ += seconds;
        if (screen_ == "part_difficulty_screen" && in_screen_ > 4) {
            Go("game_screen");
            position_ = 0;
        } else if (screen_ == "game_screen" && !paused_) {
            // the whole song in song_s_ seconds
            position_ += seconds * highlighted_->seconds / song_s_;
            if (position_ >= highlighted_->seconds) Go("coop_endgame_screen");
        }
    }
    GameView View(const std::string& url) const {
        GameView v;
        v.screen = screen_;
        v.in_game = screen_ == "game_screen" || screen_ == "coop_endgame_screen";
        v.paused = paused_;
        if (highlighted_ && v.in_game) {
            v.shortname = highlighted_->shortname;
            v.title = highlighted_->title;
            v.artist = highlighted_->artist;
            v.length_ms = highlighted_->seconds * 1000;
            v.position_ms = static_cast<int32_t>(position_ * 1000);
            v.score = static_cast<int64_t>(position_ * 1234);
        }
        v.controllers = {true, true, true, false};
        constexpr int kControllers[] = {1, 0, 2, -1}, kTracks[] = {1, 0, 3, -1};
        for (size_t i = 0; i < v.band.size(); i++) {
            v.band[i] = {{true, joined_[i], false, false}, kControllers[i], joined_[i] ? kTracks[i] : -1};
        }
        v.volume = volume_;
        v.muted = muted_;
        v.venue = venue_;
        v.venues = {"Random", "Small clubs", "Arenas", "Festivals"};
        v.url = url;
        return v;
    }

private:
    void Go(const char* screen) { screen_ = screen, in_screen_ = 0; }
    void Green() {
        if (screen_ == "song_select_screen" && highlighted_) Go("part_difficulty_screen");
        else if (screen_ == "coop_endgame_screen" && in_screen_ > results_s_ * 0.2) Go("song_select_screen");
    }

    double song_s_, results_s_;
    std::array<bool, 4> joined_{true, true, false, false};
    std::string screen_ = "song_select_screen";
    double in_screen_ = 0, position_ = 0;
    const SongRow* highlighted_ = nullptr;
    bool paused_ = false, muted_ = false;
    int volume_ = 100;
    std::string venue_ = "Random";
};

std::vector<CatalogSong> Songs() {
    std::vector<CatalogSong> out;
    for (const SongRow& s : kSongs) {
        CatalogSong song;
        song.song = {s.shortname, s.title, s.artist, s.seconds * 1000, 0};
        song.genre = s.genre;
        song.year = s.year;
        std::vector<std::pair<std::string, int32_t>> tiers;
        const auto part = [&](const char* name, int tier) {
            if (tier >= 0) tiers.emplace_back(name, tier);
        };
        part("guitar", s.guitar);
        part("bass", s.bass);
        part("drum", s.drums);
        part("keys", s.keys);
        part("vocals", s.voice);
        SetParts(song, tiers, s.vocals);
        out.push_back(std::move(song));
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    const double song_s = argc > 1 ? std::atof(argv[1]) : 60;
    const double results_s = argc > 2 ? std::atof(argv[2]) : 10;
    PretendGame game(song_s, results_s);
    Party party(game);
    party.SetPin("1234");
    party.SetCatalog(Songs());
    std::string url;
    std::mutex mutex;  // the party's, with the page online
    Relay relay({
        .send = [](const std::string& to, const Relay::Request& r) {
            const web::Reply a = web::Send({.method = "POST", .url = to, .headers = r.headers, .body = r.body, .timeout_ms = r.timeout_ms});
            return Relay::Answer{a.status, a.body, a.error};
        },
        .config = [&] { return Relay::Config{argc > 3 && game.online, argc > 3 ? argv[3] : "", argc > 4 ? argv[4] : ""}; },
        .state = [&] { std::lock_guard lock(mutex); return party.Online(); },
        .guests = [&] { std::lock_guard lock(mutex); return party.OnlineGuests(); },
        .songs = [&] { std::lock_guard lock(mutex); return party.CatalogJson(); },
        .call = [&](const std::string& body, const std::string& device) {
            std::lock_guard lock(mutex);
            return party.Call(body, device, std::time(nullptr), Clock::now(), true);
        },
    });
    if (argc > 3) {
        // until the process ends
        std::thread([&] { while (true) std::this_thread::sleep_for(relay.Calls()); }).detach();
        std::thread([&] {
            while (true) {
                relay.States(Relay::Clock::now());
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }).detach();
    }
    Clock::time_point last = Clock::now();
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto now = Clock::now();
        const OnlineStatus online = relay.Status(now);
        std::unique_lock lock(mutex);
        party.SetOnlineStatus(online);
        game.Pass(std::chrono::duration<double>(now - last).count());
        last = now;
        party.Tick(game.View(url), game, std::time(nullptr), now);
        const auto in = json::Parse(line);
        std::string out = "{}";
        if (in && !(*in)["qr"].Text().empty()) {
            url = (*in)["qr"].Text();
            const auto code = song_pick_qr::Encode(url, song_pick_qr::kQuiet);
            out = "{\"online\":" + http::JsonString(online.connected ? online.url : "") + ",\"svg\":" + http::JsonString(code ? song_pick_qr::Svg(*code) : "") + "}";
        } else if (in && (*in)["songs"].Bool()) {
            out = *party.CatalogJson();
        } else if (in && (*in)["body"].IsString()) {
            out = party.Call((*in)["body"].Text(), (*in)["client"].Text(), std::time(nullptr), now);
        }
        lock.unlock();
        std::cout << out << std::endl;
    }
    // not by way of main's end, with the threads using what's here
    std::_Exit(0);
}
