#include "party.h"
#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include "party_api.h"
#include "party_input.h"
#include "party_relay.h"
#include "queue_preview.h"
#include "src/Audio/master_volume.h"
#include "src/Game/Script.h"
#include "src/Hooks/auto_singer.h"
#include "src/Hooks/song_pause.h"
#include "src/Input/last_press.h"
#include "src/Launcher/config_file.h"
#include "src/Lights/hotspot.h"
#include "src/Net/ha_commands.h"
#include "src/Net/http_game.h"
#include "src/Net/http_server.h"
#include "src/Net/local_address.h"
#include "src/Net/song_pick_qr_model.h"
#include "src/Net/web_client.h"
#include "src/Test/game_state.h"
#include "src/notices.h"
#include "src/settings.h"

namespace band3::party_queue {

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

constexpr char kFile[] = "party_queue.json";
constexpr auto kTick = std::chrono::milliseconds(100);
constexpr auto kSaveEvery = std::chrono::seconds(1);
// how often the game's songs are checked for new ones, never during a song
constexpr auto kSongsEvery = std::chrono::seconds(30);
constexpr auto kSongsRetry = std::chrono::seconds(3);
constexpr auto kOnlineEvery = std::chrono::milliseconds(250);
constexpr auto kUrlEvery = std::chrono::seconds(5);
// a frame reads this many songs' details
constexpr size_t kSongsChunk = 50;
// a queue saved longer ago than this was another night's
constexpr auto kSameParty = std::chrono::hours(12);

int64_t UnixNow() { return static_cast<int64_t>(std::time(nullptr)); }

fs::path& ConfigPath() {
    static auto* path = new fs::path;
    return *path;
}

// a setting changed from here, kept in band3.toml
void Keep(const char* name, launcher::ConfigValue value) {
    if (ConfigPath().empty()) return;
    const launcher::ConfigEdit edits[] = {{name, std::move(value)}};
    const auto saved = launcher::SaveConfigFile(ConfigPath(), edits);
    if (!saved.ok) REXLOG_WARN("Party queue: couldn't save {}: {}", name, saved.error);
}

class GameControl final : public Party::Control {
public:
    bool Press(int player, uint16_t buttons) override { return PressRemote(player, buttons); }
    void Leave(int player) override { RequestLeave(player - 1); }
    void Pause() override { song_pause::Pause(); }
    void Resume() override { song_pause::ResumeAny(); }
    void SetVolume(int percent) override { audio::SetVolume(percent); }
    void SetMuted(bool muted) override { audio::SetMuted(muted); }
    bool SetVenue(const std::string& venue) override {
        const auto value = ha::VenueValue(venue);
        if (!value) return false;
        settings::SetSessionVenue(*value);
        return true;
    }
    std::string NewToken() override {
        static constexpr char kHex[] = "0123456789abcdef";
        std::random_device random;
        std::string out;
        for (int i = 0; i < 4; i++) {
            const uint32_t bits = random();
            for (int shift = 0; shift < 32; shift += 4) out += kHex[(bits >> shift) & 15];
        }
        return out;
    }
    void SetOnline(bool on) override {
        if (REXCVAR_GET(party_online) == on) return;
        rex::cvar::SetFlagByName("party_online", on ? "true" : "false");
        Keep("party_online", on);
    }
    void Announce(const std::string& title, const std::string& line, const std::string& detail) override {
        notices::Notice notice;
        notice.key = "party_queue";
        notice.title = title;
        notice.line = line;
        notice.detail = detail;
        notices::Post(std::move(notice));
    }
};

// What the main menu's Choose Songs does (ui/main/main_hub.dta's
// qp_quickplay.btn), for the first player in the band. The menu then opens the
// song list itself, once the band is ready. Not while it's waiting for
// something already. RunScript has no macros: 4 is kNetUI_WaitingChooseSong, 1
// is kMainHubOverride_Waiting.
constexpr char kOpenLibraryScript[] = R"({if {&& {== {ui current_screen} main_hub_screen} {! {main_hub_panel get_override}}}
   {do
      ($band3_first 0)
      {user_mgr foreach_local_user $band3_user
         {if {&& {! $band3_first} {$band3_user is_participating}}
            {set $band3_first $band3_user}}}
      {if $band3_first
         {profile_mgr set_primary_profile_by_user $band3_first}
         {net_sync set_ui_state 4}
         {main_hub_panel set_override 1}}}})";

// The autopilot's hands on the game. A song is selected on the game thread, on
// a thread that waits for it, so the queue never waits with it.
class PilotGame final : public Autopilot::Game {
public:
    explicit PilotGame(const Party& party) : party_(party) {}

    Select SelectSong(const std::string& shortname) override {
        if (pending_) {
            if (!pending_->done.load(std::memory_order_acquire)) return Select::kBusy;
            const auto answer = std::exchange(pending_, nullptr);
            if (answer->shortname == shortname) return answer->result;
        }
        const auto now = Clock::now();
        // taking the list's filters off rebuilds it, so not on every try
        const bool clear = !cleared_ || now - *cleared_ > std::chrono::seconds(8);
        if (clear) cleared_ = now;
        auto job = std::make_shared<Job>();
        job->shortname = shortname;
        pending_ = job;
        std::thread([job, clear] {
            http::game::HighlightResult result = http::game::HighlightResult::kNotInLibrary;
            const bool ran = http::RunOnGameThreadAndWait([&](PPCContext& ctx, uint8_t* base) {
                result = http::game::HighlightSong(ctx, base, job->shortname, clear);
            });
            job->result = !ran ? Select::kNotInLibrary : Map(result);
            job->done.store(true, std::memory_order_release);
        }).detach();
        return Select::kBusy;
    }
    void OpenLibrary() override {
        std::thread([] {
            http::RunOnGameThreadAndWait(
                [](PPCContext& ctx, uint8_t* base) { RunScriptInMainDir(ctx, base, kOpenLibraryScript); });
        }).detach();
    }
    bool PressGreen() override {
        return PressRemote(party_.Settings().menu_player, input::xbox::kButtonA);
    }

private:
    struct Job {
        std::string shortname;
        Select result = Select::kBusy;
        std::atomic<bool> done{false};
    };
    static Select Map(http::game::HighlightResult result) {
        using R = http::game::HighlightResult;
        switch (result) {
            case R::kHighlighted: return Select::kHighlighted;
            case R::kUnknownSong: return Select::kUnknownSong;
            case R::kHidden: return Select::kHidden;
            case R::kSetlist: return Select::kSetlist;
            case R::kNotInLibrary: break;
        }
        return Select::kNotInLibrary;
    }

    const Party& party_;
    std::shared_ptr<Job> pending_;
    std::optional<Clock::time_point> cleared_;
};

struct Runtime;
Relay::Ports RelayPorts(Runtime& rt);

// never destroyed: closing the window ends the process with the thread and
// requests still running
struct Runtime {
    std::mutex mutex;  // party, pilot
    GameControl control;
    Party party{control};
    PilotGame pilot{party};
    Relay relay{RelayPorts(*this)};

    std::thread thread;
    std::mutex wake_mutex;
    std::condition_variable wake;
    bool stopping = false;

    std::mutex url_mutex;
    std::string url;        // here
    std::string guest_url;  // or online, while it's there
    std::string wifi, password;  // band3's own network, while phones can join it

    std::mutex screen_mutex;
    std::shared_ptr<const ScreenInfo> screen;
    void Show(std::shared_ptr<const ScreenInfo> info) {
        std::lock_guard lock(screen_mutex);
        screen = std::move(info);
    }
};

Relay::Ports RelayPorts(Runtime& rt) {
    return {
        .send = [](const std::string& url, const Relay::Request& r) {
            web::Reply reply = web::Send({.method = "POST", .url = url, .headers = r.headers, .body = r.body,
                                          .timeout_ms = r.timeout_ms});
            return Relay::Answer{reply.status, std::move(reply.body), std::move(reply.error)};
        },
        .config = [] {
            std::string server = REXCVAR_GET(party_online_server);
            while (server.ends_with('/')) server.pop_back();
            return Relay::Config{On() && REXCVAR_GET(party_online), std::move(server), REXCVAR_GET(party_online_token)};
        },
        .state = [&rt] {
            std::lock_guard lock(rt.mutex);
            return rt.party.Online();
        },
        .guests = [&rt] {
            std::lock_guard lock(rt.mutex);
            return rt.party.OnlineGuests();
        },
        .songs = [] { return SongsJson(); },
        .call = [](const std::string& body, const std::string& device) { return Api(body, device, true); },
    };
}

Runtime& Rt() {
    static auto* runtime = new Runtime;
    return *runtime;
}

fs::path FilePath() {
    return band3::sdk::UserRoot() / kFile;
}

void Load(Runtime& rt) {
    std::error_code ec;
    const fs::path path = FilePath();
    const auto written = fs::last_write_time(path, ec);
    if (ec) return;
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    const bool same = fs::file_time_type::clock::now() - written < kSameParty;
    std::lock_guard lock(rt.mutex);
    if (!rt.party.Load(text.str(), same)) {
        REXLOG_WARN("Party queue: {} isn't one band3 can read, starting with an empty queue", rex::string::PathToUTF8(path));
    } else if (same) {
        REXLOG_INFO("Party queue: {} song(s) and {} guest(s) kept from before", rt.party.TheQueue().Size(),
                    rt.party.TheQueue().Guests().size());
    }
}

bool Write(const std::string& text) {
    const fs::path path = FilePath();
    fs::path temp = path;
    temp += ".partial";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << text;
        file.flush();
        if (!file) return false;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    return !ec;
}

// party_host_pin, made and saved the first time: six digits, for a phone's
// number pad
std::string HostPin() {
    std::string pin = REXCVAR_GET(party_host_pin);
    if (!pin.empty()) return pin;
    std::random_device random;
    std::uniform_int_distribution<int> digit(0, 9);
    for (int i = 0; i < 6; i++) pin += static_cast<char>('0' + digit(random));
    rex::cvar::SetFlagByName("party_host_pin", pin);
    Keep("party_host_pin", pin);
    REXLOG_INFO("Party queue: made a host PIN: it's in Settings > Game > Party");
    return pin;
}

// where a phone opens the page, as the Music Library's QR code has it
std::string FindUrl() {
    const auto listening = http::ListeningOn();
    if (!listening) return {};
    const lights::hotspot::Status hotspot = lights::hotspot::Current();
    std::string local;
    if (listening->address == "0.0.0.0") {
        local = lights::hotspot::PhonesCanJoin(hotspot) ? hotspot.address : net::LocalAddress();
    }
    return song_pick_qr::PageUrl(listening->address, local, listening->port);
}

GameView View(const std::string& url) {
    const test::GameStateSnapshot game = test::GameState::Get().Snapshot();
    GameView view;
    view.screen = game.screen;
    view.in_game = game.in_game;
    view.paused = game.paused;
    view.shortname = game.song_shortname;
    view.title = game.song_name;
    view.artist = game.song_artist;
    view.position_ms = game.song_ms;
    view.length_ms = game.song_length_ms;
    view.score = game.score;
    view.controllers = ConnectedPads();
    view.band = Band();
    const auto idle = IdlePads();
    for (size_t i = 0; i < idle.size(); i++) view.band[i].idle_s = idle[i];
    view.idle_s = std::chrono::duration<double>(Clock::now() - input::LastPress()).count();
    view.volume = audio::Volume();
    view.muted = audio::Muted();
    view.venue = ha::VenueLabel(settings::ForcedVenue());
    for (const auto& venue : ha::kVenueOptions) view.venues.emplace_back(venue.label);
    view.url = url;
    return view;
}

// the game's songs, a few a frame; nullopt while the game is busy, or when
// they're the ones in `ids` already
std::optional<std::vector<CatalogSong>> ReadSongs(std::vector<int32_t>& ids) {
    std::vector<int32_t> now;
    if (!http::RunOnGameThreadAndWait(
            [&now](PPCContext& ctx, uint8_t* base) { now = http::game::RankedIds(ctx, base); })) {
        return std::nullopt;
    }
    if (now.empty() || now == ids) return std::nullopt;
    std::vector<CatalogSong> songs;
    songs.reserve(now.size());
    for (size_t at = 0; at < now.size(); at += kSongsChunk) {
        const size_t end = std::min(at + kSongsChunk, now.size());
        if (!http::RunOnGameThreadAndWait([&](PPCContext& ctx, uint8_t* base) {
                for (size_t i = at; i < end; i++) {
                    const auto info = http::game::Song(ctx, base, now[i]);
                    auto details = http::game::Details(ctx, base, {now[i]});
                    if (!info || details.empty()) continue;
                    CatalogSong song;
                    song.song.shortname = http::ToUtf8(info->shortname);
                    song.song.title = http::ToUtf8(info->title);
                    song.song.artist = http::ToUtf8(info->artist);
                    song.song.length_ms = details[0].length_ms;
                    song.genre = http::ToUtf8(details[0].genre);
                    song.year = details[0].year;
                    SetParts(song, details[0].tiers, details[0].vocal_parts);
                    songs.push_back(std::move(song));
                }
            })) {
            return std::nullopt;
        }
    }
    ids = std::move(now);
    return songs;
}

// Reading the songs waits on the game, so it has a thread of its own
void SongsThread(Runtime& rt) {
    std::vector<int32_t> ids;
    auto wait = [&](std::chrono::milliseconds time) {
        std::unique_lock lock(rt.wake_mutex);
        return !rt.wake.wait_for(lock, time, [&] { return rt.stopping; });
    };
    auto next = kSongsRetry;
    while (wait(next)) {
        next = kSongsRetry;
        if (!On()) continue;
        // a song is no time to read thousands, but once with none there's no queue
        if (!ids.empty() && test::GameState::Get().InGame()) continue;
        if (auto songs = ReadSongs(ids)) {
            REXLOG_INFO("Party queue: {} songs to ask for", songs->size());
            std::lock_guard lock(rt.mutex);
            rt.party.SetCatalog(std::move(*songs));
        }
        if (!ids.empty()) next = kSongsEvery;
    }
}

// The guests' page online. A request there can wait for half a minute, which
// closing the game doesn't: these are never joined, and what they use is never
// destroyed.
void StartRelay(Runtime& rt) {
    static bool started = false;
    if (std::exchange(started, true)) return;
    std::thread([&rt] {
        while (true) std::this_thread::sleep_for(std::max(rt.relay.Calls(), std::chrono::milliseconds(10)));
    }).detach();
    std::thread([&rt] {
        while (true) {
            rt.relay.States(Relay::Clock::now());
            std::this_thread::sleep_for(kOnlineEvery);
        }
    }).detach();
}

// says on the TV that the page online has gone, or why it won't come up, once,
// and when that's over
class OnlineNews {
public:
    void Step(const OnlineStatus& now) {
        const OnlineStatus before = std::exchange(before_, now);
        if (!now.on) {
            told_ = false;
        } else if (now.connected) {
            if (before.connected) return;
            REXLOG_INFO("Party queue: the guests' page is online");  // not where: its code is a key
            // in the place of the one that said it wasn't
            if (std::exchange(told_, false)) Say("The online page is working", "Guests can join from anywhere with the code on screen", "");
        } else if (before.connected) {
            REXLOG_WARN("Party queue: the guests' page online is out of reach: {}", now.problem);
            told_ = true;
            Say("The online page is out of reach", "Guests can join on your Wi-Fi with the code on screen", now.problem);
        } else if (!now.problem.empty() && now.problem != before.problem) {
            REXLOG_WARN("Party queue: the guests' page isn't online: {}", now.problem);
            if (!std::exchange(told_, true)) Say("The online page isn't working", now.problem, "Guests can join on your Wi-Fi");
        }
    }

private:
    static void Say(const std::string& title, const std::string& line, const std::string& detail) {
        notices::Notice notice;
        notice.key = "party_online";
        notice.title = title;
        notice.line = line;
        notice.detail = detail;
        notices::Post(std::move(notice));
    }
    OnlineStatus before_;
    bool told_ = false;  // that it isn't there
};

void Run(Runtime& rt) {
    std::thread songs([&rt] { SongsThread(rt); });
    OnlineNews online_news;
    uint64_t saved = 0;
    Clock::time_point last_save{}, last_url{};
    bool first = true, on_before = false, warned = false;
    {
        std::lock_guard lock(rt.mutex);
        saved = rt.party.Revision();
    }
    const auto save = [&] {
        std::string text;
        uint64_t revision;
        {
            std::lock_guard lock(rt.mutex);
            revision = rt.party.Revision();
            if (revision == saved) return;
            text = rt.party.Save();
        }
        if (Write(text)) {
            saved = revision;
            warned = false;
        } else if (!warned) {
            warned = true;
            REXLOG_WARN("Party queue: couldn't write {}", rex::string::PathToUTF8(FilePath()));
        }
    };
    while (true) {
        {
            std::unique_lock lock(rt.wake_mutex);
            if (rt.wake.wait_for(lock, kTick, [&] { return rt.stopping; })) break;
        }
        const bool on = On();
        if (on != on_before) {
            on_before = on;
            REXLOG_INFO("Party queue: {}", on ? "on" : "off");
        }
        if (!on) {
            // switching it off in the settings always gives the menus back
            SetLockRules({});
            SetBandRules({});
            SetBandNames({});
            SetBandPicks({}, 0);
            auto_singer::SetSignUp({});
            SetPreviewSong({});
            rt.Show(nullptr);
            continue;
        }
        const auto now = Clock::now();
        if (first || now - last_url >= kUrlEvery) {
            first = false;
            last_url = now;
            const std::string url = FindUrl();
            const lights::hotspot::Status hotspot = lights::hotspot::Current();
            const bool join = lights::hotspot::PhonesCanJoin(hotspot);
            std::lock_guard lock(rt.url_mutex);
            rt.url = url;
            rt.wifi = join ? hotspot.name : std::string();
            rt.password = join ? hotspot.password : std::string();
        }
        std::string url;
        auto screen = std::make_shared<ScreenInfo>();
        std::string wifi, password;
        {
            std::lock_guard lock(rt.url_mutex);
            url = rt.url;
            wifi = rt.wifi;
            password = rt.password;
        }
        const std::string pin = HostPin();
        const GameView view = View(url);
        if (REXCVAR_GET(party_online)) StartRelay(rt);
        const OnlineStatus online = rt.relay.Status(now);
        online_news.Step(online);
        std::string guest_url;
        {
            std::lock_guard lock(rt.mutex);
            rt.party.SetPin(pin);
            rt.party.SetOnlineStatus(online);
            rt.party.Tick(view, rt.pilot, UnixNow(), now);
            // It presses nothing while the highlight settles, which is when
            // the Music Library would bring in new songs and make its list
            // again under it (src/Hooks/library_refresh_wait.cpp)
            if (rt.party.ThePilot().Busy()) input::NotePress(input::xbox::kButtonA, 0);
            LockRules rules = rt.party.Lock(now);
            *screen = rt.party.Screen(now);
            // no host's page to press the buttons from: never a hold
            if (!http::ListeningOn()) {
                rules.lock = false;
                if (screen->kind == ScreenKind::kBoard) screen->kind = ScreenKind::kNone;
            }
            SetLockRules(rules);
            const HostSettings& set = rt.party.Settings();
            const bool board = screen->kind == ScreenKind::kBoard;
            SetBandRules({true, set.no_fail && rt.party.QueuedSong(), set.keep_playing && rules.lock && rules.players_join, board,
                          board && screen->over_scene});
            SetBandNames(rt.party.Names());
            SetBandPicks(rt.party.Picks(), rt.party.Starts());
            auto_singer::SetSignUp(rt.party.Singer());
            // the song list plays it, so only over that
            const bool preview = board && screen->over_scene && !screen->next.empty();
            SetPreviewSong(preview ? screen->next.front().shortname : std::string());
            guest_url = rt.party.GuestUrl();
        }
        // no need of the PC's own Wi-Fi for the page online
        if (guest_url != url) wifi.clear();
        {
            std::lock_guard lock(rt.url_mutex);
            rt.guest_url = guest_url;
        }
        screen->url = guest_url;
        screen->wifi = wifi;
        screen->password = password;
        rt.Show(screen->kind == ScreenKind::kNone ? nullptr : std::move(screen));
        if (now - last_save >= kSaveEvery) {
            last_save = now;
            save();
        }
    }
    save();
    SetLockRules({});
    SetBandRules({});
    SetBandNames({});
    SetBandPicks({}, 0);
    auto_singer::SetSignUp({});
    SetPreviewSong({});
    rt.Show(nullptr);
    songs.join();
}

}  // namespace

bool On() { return REXCVAR_GET(party_queue) && http::Enabled(); }

void Start(const fs::path& config_path) {
    // nothing to serve it: party_queue applies at once, http_enabled at a start
    if (!http::Enabled()) {
        if (REXCVAR_GET(party_queue)) {
            REXLOG_WARN("Party queue: it needs the Web song browser (http_enabled) on, then a restart");
        }
        return;
    }
    Runtime& rt = Rt();
    if (rt.thread.joinable()) return;
    ConfigPath() = config_path;
    rt.stopping = false;
    Load(rt);
    rt.thread = std::thread([&rt] { Run(rt); });
}

void Stop() {
    Runtime& rt = Rt();
    if (!rt.thread.joinable()) return;
    {
        std::lock_guard lock(rt.wake_mutex);
        rt.stopping = true;
    }
    rt.wake.notify_all();
    rt.thread.join();
}

std::string Api(std::string_view body, const std::string& client, bool online) {
    Runtime& rt = Rt();
    std::lock_guard lock(rt.mutex);
    const auto now = Clock::now();
    std::string reply = rt.party.Call(body, client, UnixNow(), now, online);
    // the lock follows the host's switch at once
    LockRules rules = rt.party.Lock(now);
    if (!On()) rules.lock = false;
    SetLockRules(rules);
    return reply;
}

std::shared_ptr<const std::string> SongsJson() {
    Runtime& rt = Rt();
    std::lock_guard lock(rt.mutex);
    return rt.party.CatalogJson();
}

std::shared_ptr<const ScreenInfo> Screen() {
    Runtime& rt = Rt();
    std::lock_guard lock(rt.screen_mutex);
    return rt.screen;
}

std::string QrSvg() {
    Runtime& rt = Rt();
    std::string url;
    {
        std::lock_guard lock(rt.url_mutex);
        url = rt.guest_url;
    }
    if (url.empty()) return {};
    const auto code = song_pick_qr::Encode(url, song_pick_qr::kQuiet);
    return code ? song_pick_qr::Svg(*code) : std::string();
}

}  // namespace band3::party_queue
