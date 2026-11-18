#include "home_assistant.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>
#include <rex/logging/logger.h>
#include "src/Audio/master_volume.h"
#include "src/Content/game_song_list.h"
#include "src/Hooks/song_pause.h"
#include "src/app_quit.h"
#include "src/build_tag.h"
#include "src/settings.h"
#include "src/Test/game_state.h"
#include "discord.h"
#include "events.h"
#include "ha_commands.h"
#include "ha_entities.h"
#include "http_game.h"
#include "http_server.h"
#include "mqtt_client.h"
#include "web_client.h"

namespace band3::ha {

namespace {

using Clock = std::chrono::steady_clock;

// how often the webhook's watcher looks at the game state, as the MQTT
// client's produce is called
constexpr std::chrono::milliseconds kWatchTick{50};
// a POST's whole budget: a trigger that comes late is worse than none
constexpr int kPostTimeoutMs = 2000;
// payloads waiting to be POSTed; past this the oldest go, so a Home Assistant
// that stopped answering can't pile them up
constexpr size_t kQueueLimit = 16;
// at most one "queue full" warning this often
constexpr std::chrono::seconds kDropWarnInterval{30};
// how long Stop waits for a POST in flight before it leaves it be
constexpr std::chrono::milliseconds kPosterStopWait{2500};

// The webhook's threads share this. They hold it themselves, so a poster left
// behind in a slow POST (see Stop) still has it after Stop lets go.
struct Webhook {
    std::string url;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::string> queue;
    bool stop = false;
    bool poster_done = false;
    // dropped since the last warning, and when that warning went
    int dropped = 0;
    std::optional<Clock::time_point> warned;
};

// commands waiting for the command thread; past this the oldest go
constexpr size_t kCommandQueueLimit = 8;
// how often the command thread looks at a Pause or Resume under way
constexpr std::chrono::milliseconds kCommandTick{50};
// how long Stop waits for a command in flight (one waiting on the game)
constexpr std::chrono::milliseconds kCommandStopWait{1000};

// Home Assistant's commands (ha_commands.h): the MQTT client's thread queues
// what comes in, and a thread of their own runs them, so a command waiting on
// the game never holds up the connection. Shared like Webhook, for the same
// reason: a thread left in a slow game job still has it after Stop.
struct Commands {
    struct Item {
        // a message, or (subscribed) the broker's answer to the subscription
        mqtt::Incoming message;
        std::optional<bool> subscribed;
    };
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Item> queue;
    bool stop = false;
    bool done = false;
    int dropped = 0;
    std::optional<Clock::time_point> warned;
    // what the entities show, from the thread, for the publisher
    std::string last_command;
    std::string last_command_attributes;
    std::string song_asked;
};

// the game as the commands see it
class CommandGame final : public GameControl {
public:
    bool Gameplay() override { return song_pause::Gameplay(); }
    bool Paused() override { return song_pause::Paused(); }
    bool PauseBusy() override { return song_pause::Busy(); }
    bool PauseMenuOpen() override { return song_pause::MenuOpen(); }
    void Pause() override { song_pause::Pause(); }
    void ResumeAny() override { song_pause::ResumeAny(); }

    std::vector<Song> Songs() override {
        std::vector<Song> songs;
        for (content::ListedSong& listed : content::LastGameSongs()) {
            songs.push_back({std::move(listed.shortname), std::move(listed.title)});
        }
        return songs;
    }
    Jump JumpTo(const std::string& shortname) override {
        auto result = http::game::JumpResult::kNotInLibrary;
        if (!http::RunOnGameThreadAndWait([&result, &shortname](PPCContext& ctx, uint8_t* base) {
                result = http::game::JumpToSong(ctx, base, shortname);
            })) {
            return Jump::kBusy;
        }
        switch (result) {
        case http::game::JumpResult::kJumped: return Jump::kJumped;
        case http::game::JumpResult::kNotInLibrary: return Jump::kNotInLibrary;
        case http::game::JumpResult::kUnknownSong: return Jump::kUnknownSong;
        }
        return Jump::kUnknownSong;
    }

    std::string ForcedVenue() override { return settings::ForcedVenue(); }
    void SetSessionVenue(const std::string& value) override { settings::SetSessionVenue(value); }

    int Volume() override { return audio::Volume(); }
    bool Muted() override { return audio::Muted(); }
    void SetVolume(int percent) override { audio::SetVolume(percent); }
    void SetMuted(bool muted) override { audio::SetMuted(muted); }

    bool Quit() override { return app::Quit(); }
};

// Start and Stop, one at a time
std::mutex g_control;
bool g_started = false;
std::atomic<bool> g_configured{false};
std::atomic<bool> g_mqtt{false};
// whether NoteStageKit keeps the lights, and the lights (PackStageKit's word)
std::atomic<bool> g_stagekit_on{false};
std::atomic<uint64_t> g_stagekit{0};
Options g_options;
std::shared_ptr<Webhook> g_webhook;
std::thread g_watcher;
std::thread g_poster;
std::shared_ptr<Commands> g_commands;
std::thread g_commander;

// never destroyed: its thread may still be running when the process exits
// without OnShutdown (closing the window), and must not meet a destructor
mqtt::Client& Client() {
    static auto* client = new mqtt::Client;
    return *client;
}

// the PC's name as the system has it, UTF-8
std::string PcName() {
#ifdef _WIN32
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD length = static_cast<DWORD>(std::size(name));
    if (!GetComputerNameW(name, &length) || length == 0) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(length), nullptr, 0,
                                          nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(length), out.data(), bytes, nullptr,
                        nullptr);
    return out;
#else
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0) return {};
    return name;
#endif
}

// this process's id, for an MQTT client id no other band3 on the PC shares
unsigned long ProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

// what the hooks have kept, as HA is told it
GameView CurrentView() {
    const test::GameStateSnapshot game = test::GameState::Get().Snapshot();
    GameView view;
    view.screen = discord::detail::ToUtf8(game.screen);
    view.in_game = game.in_game;
    view.paused = game.paused;
    view.title = discord::detail::ToUtf8(game.song_name);
    view.artist = discord::detail::ToUtf8(game.song_artist);
    view.shortname = discord::detail::ToUtf8(game.song_shortname);
    view.length_ms = game.song_length_ms;
    view.song_ms = game.song_ms;
    view.venue = discord::detail::ToUtf8(game.venue);
    view.score = game.score;
    events::BandInfo band{};
    for (size_t i = 0; i < game.band.size(); i++) {
        band.member_exists[i] = game.band[i].exists ? 1 : 0;
        band.difficulty[i] = game.band[i].difficulty;
        band.track_type[i] = game.band[i].track_type;
    }
    view.band = discord::detail::BandText(band);
    view.forced_venue = settings::ForcedVenue();
    view.volume = audio::Volume();
    view.muted = audio::Muted();
    return view;
}

// CurrentView, with what the command thread has to show
GameView CommandsView(const std::shared_ptr<Commands>& commands) {
    GameView view = CurrentView();
    if (!commands) return view;
    std::lock_guard lock(commands->mutex);
    view.last_command = commands->last_command;
    view.last_command_attributes = commands->last_command_attributes;
    view.song_asked = commands->song_asked;
    return view;
}

// the command thread: the queue's messages one at a time, and the Pause or
// Resume under way looked at between them
void RunCommands(std::shared_ptr<Commands> commands, std::string id, bool quit) {
    CommandGame game;
    CommandHandler::Config config;
    config.id = std::move(id);
    config.quit = quit;
    // only ever called on this thread
    config.report = [&commands](const Outcome& outcome) {
        std::lock_guard lock(commands->mutex);
        commands->last_command = OutcomeState(outcome);
        commands->last_command_attributes = OutcomeAttributes(outcome);
    };
    config.log = [&commands](const std::string& line, bool warning) {
        // past Stop the log may be gone
        {
            std::lock_guard lock(commands->mutex);
            if (commands->stop) return;
        }
        if (warning) {
            REXLOG_WARN("ha: {}", line);
        } else {
            REXLOG_INFO("ha: {}", line);
        }
    };
    CommandHandler handler(std::move(config), game);
    std::unique_lock lock(commands->mutex);
    while (!commands->stop) {
        commands->cv.wait_for(lock, kCommandTick,
                              [&] { return commands->stop || !commands->queue.empty(); });
        if (commands->stop) break;
        std::optional<Commands::Item> item;
        if (!commands->queue.empty()) {
            item = std::move(commands->queue.front());
            commands->queue.pop_front();
        }
        lock.unlock();
        if (item && item->subscribed) {
            if (*item->subscribed) {
                handler.SubscriptionGranted();
            } else {
                handler.SubscriptionRefused();
            }
        } else if (item) {
            handler.Receive(item->message.topic, item->message.payload, item->message.retain,
                            Clock::now());
        }
        handler.Poll(Clock::now());
        const std::string asked = handler.SongAsked();
        lock.lock();
        commands->song_asked = asked;
    }
    commands->done = true;
    commands->cv.notify_all();
}

// from the MQTT client's thread: one more for the command thread
void QueueCommand(const std::shared_ptr<Commands>& commands, Commands::Item item) {
    int dropped = 0;
    {
        std::lock_guard lock(commands->mutex);
        if (commands->stop) return;
        if (commands->queue.size() >= kCommandQueueLimit) {
            commands->queue.pop_front();
            commands->dropped++;
        }
        commands->queue.push_back(std::move(item));
        const Clock::time_point now = Clock::now();
        if (commands->dropped > 0 &&
            (!commands->warned || now - *commands->warned >= kDropWarnInterval)) {
            dropped = std::exchange(commands->dropped, 0);
            commands->warned = now;
        }
    }
    commands->cv.notify_all();
    if (dropped > 0) {
        REXLOG_WARN("ha: commands coming faster than they run, dropped {}", dropped);
    }
}

void StopCommands() {
    if (!g_commands) return;
    std::shared_ptr<Commands> commands = std::move(g_commands);
    {
        std::lock_guard lock(commands->mutex);
        commands->stop = true;
    }
    commands->cv.notify_all();
    bool done;
    {
        std::unique_lock lock(commands->mutex);
        done = commands->cv.wait_for(lock, kCommandStopWait, [&] { return commands->done; });
    }
    if (!g_commander.joinable()) return;
    // a song pick waiting on a game that's closing isn't worth holding band3's
    // exit for; the thread keeps its own hold on `commands`
    if (done) {
        g_commander.join();
    } else {
        g_commander.detach();
    }
}

// the client's lines: its comings and goings are news, the rest are failures
void LogMqtt(const std::string& line) {
    if (line.starts_with("connecting to ") || line.starts_with("connected to ")) {
        REXLOG_INFO("ha: {}", line);
    } else {
        REXLOG_WARN("ha: {}", line);
    }
}

// the URL as the log shows it, without a query string
std::string_view WithoutQuery(std::string_view url) {
    return url.substr(0, url.find('?'));
}

// the watcher's thread: the dashboard's payloads, from the game state as it changes
void Watch(std::shared_ptr<Webhook> hook) {
    WebhookWatcher watcher;
    std::unique_lock lock(hook->mutex);
    while (!hook->stop) {
        lock.unlock();
        std::vector<std::string> payloads = watcher.Changes(CurrentView());
        lock.lock();
        if (!payloads.empty()) {
            int dropped = 0;
            for (std::string& payload : payloads) {
                if (hook->queue.size() >= kQueueLimit) {
                    hook->queue.pop_front();
                    hook->dropped++;
                }
                hook->queue.push_back(std::move(payload));
            }
            const Clock::time_point now = Clock::now();
            if (hook->dropped > 0 &&
                (!hook->warned || now - *hook->warned >= kDropWarnInterval)) {
                dropped = std::exchange(hook->dropped, 0);
                hook->warned = now;
            }
            hook->cv.notify_all();
            if (dropped > 0) {
                REXLOG_WARN("ha: webhook queue full, dropped {} payload{}", dropped,
                            dropped == 1 ? "" : "s");
            }
        }
        hook->cv.wait_for(lock, kWatchTick, [&] { return hook->stop; });
    }
}

// the poster's thread: one POST at a time, no retries
void Post(std::shared_ptr<Webhook> hook) {
    // the failure logged last, so a Home Assistant that's down is said once
    std::string last_error;
    std::unique_lock lock(hook->mutex);
    while (true) {
        hook->cv.wait(lock, [&] { return hook->stop || !hook->queue.empty(); });
        if (hook->stop) break;
        const std::string payload = std::move(hook->queue.front());
        hook->queue.pop_front();
        lock.unlock();
        const web::Reply reply = web::PostJson(hook->url, payload, kPostTimeoutMs);
        std::string error;
        if (reply.status == 0) {
            error = reply.error.empty() ? "no reply" : reply.error;
        } else if (reply.status < 200 || reply.status > 299) {
            error = "HTTP " + std::to_string(reply.status);
        }
        lock.lock();
        // past Stop the log may be gone
        if (hook->stop) break;
        if (error.empty()) {
            last_error.clear();
        } else if (error != last_error) {
            last_error = error;
            REXLOG_WARN("ha: webhook: {}", error);
        }
    }
    hook->poster_done = true;
    hook->cv.notify_all();
}

void StopWebhook() {
    if (!g_webhook) return;
    std::shared_ptr<Webhook> hook = std::move(g_webhook);
    {
        std::lock_guard lock(hook->mutex);
        hook->stop = true;
    }
    hook->cv.notify_all();
    if (g_watcher.joinable()) g_watcher.join();
    bool done;
    {
        std::unique_lock lock(hook->mutex);
        done = hook->cv.wait_for(lock, kPosterStopWait, [&] { return hook->poster_done; });
    }
    if (!g_poster.joinable()) return;
    // a POST that outlasts its timeout (WinHTTP's applies to each step) isn't
    // worth holding band3's exit for; the thread keeps its own hold on `hook`
    if (done) {
        g_poster.join();
    } else {
        g_poster.detach();
    }
}

}  // namespace

void Start() {
    std::lock_guard control(g_control);
    if (g_started) return;
    const settings::StartupSettings& s = settings::Startup();
    const bool mqtt = !s.ha_mqtt_host.empty();
    const bool webhook = !s.ha_webhook_url.empty();
    if (!mqtt && !webhook) return;
    g_started = true;
    g_configured = true;

    const std::string pc_name = PcName();
    // a prefix cleared by mistake would put the configs where HA never looks
    const std::string prefix =
        s.ha_discovery_prefix.empty() ? std::string("homeassistant") : s.ha_discovery_prefix;
    g_options = Options{PcId(pc_name), pc_name, prefix, s.ha_stagekit, BuildTag(), s.ha_commands,
                        s.ha_commands && s.ha_commands_quit};

    if (mqtt) {
        g_stagekit.store(PackStageKit({}), std::memory_order_relaxed);
        g_stagekit_on = s.ha_stagekit;
        mqtt::ClientConfig config;
        std::shared_ptr<Commands> commands;
        if (g_options.commands) {
            commands = std::make_shared<Commands>();
            g_commands = commands;
            g_commander = std::thread(RunCommands, commands, g_options.pc_id, g_options.commands_quit);
            config.subscribe = {CommandFilter(g_options.pc_id)};
            config.on_message = [commands](const mqtt::Incoming& message) {
                QueueCommand(commands, {message, std::nullopt});
            };
            config.on_subscribed = [commands](bool granted) {
                QueueCommand(commands, {{}, granted});
            };
        }
        config.host = s.ha_mqtt_host;
        config.port = static_cast<uint16_t>(std::clamp(s.ha_mqtt_port, 1, 65535));
        // A broker drops the older of two clients with one id, so two band3s
        // on one PC (a test copy beside the real one) would take each other's
        // connection over again and again; the process id keeps them apart.
        // Both still publish under band3/<id>, which is the PC's.
        config.connect.client_id = "band3_" + g_options.pc_id + "_" + std::to_string(ProcessId());
        config.connect.username = s.ha_mqtt_username;
        config.connect.password = s.ha_mqtt_password;
        config.connect.will = mqtt::Will{StatusTopic(g_options), "offline", true};
        config.connect.keepalive_s = 60;
        config.log = LogMqtt;
        // the client's thread is the only one that touches it
        auto publisher = std::make_shared<Publisher>(g_options);
        Client().Start(std::move(config), [publisher, commands](bool fresh) {
            const StageKit stagekit =
                UnpackStageKit(g_stagekit.load(std::memory_order_relaxed));
            return publisher->Changes(CommandsView(commands), stagekit, Clock::now(), fresh);
        });
        g_mqtt = true;
        REXLOG_INFO("ha: MQTT as band3/{}{}{}", g_options.pc_id,
                    s.ha_stagekit ? ", with the Stage Kit" : "",
                    !g_options.commands        ? ""
                    : g_options.commands_quit ? ", taking commands (with Quit)"
                                              : ", taking commands");
    }

    if (webhook) {
        auto hook = std::make_shared<Webhook>();
        hook->url = s.ha_webhook_url;
        g_webhook = hook;
        g_watcher = std::thread(Watch, hook);
        g_poster = std::thread(Post, hook);
        REXLOG_INFO("ha: webhook to {}", WithoutQuery(hook->url));
    }
}

void Stop() {
    std::lock_guard control(g_control);
    if (!g_started) return;
    g_started = false;
    g_stagekit_on = false;
    StopWebhook();
    // the client first: once it's stopped, no more commands come in
    if (g_mqtt) Client().Stop({mqtt::Message{StatusTopic(g_options), "offline", true}});
    StopCommands();
}

bool Configured() {
    return g_configured.load(std::memory_order_relaxed);
}

std::string StateName() {
    if (!g_mqtt.load()) return "off";
    return mqtt::StatusText(Client().GetStatus());
}

void NoteStageKit(uint8_t left, uint8_t right) {
    if (!g_stagekit_on.load(std::memory_order_relaxed)) return;
    uint64_t old = g_stagekit.load(std::memory_order_relaxed);
    while (!g_stagekit.compare_exchange_weak(
        old, PackStageKit(ApplyStageKit(UnpackStageKit(old), left, right)),
        std::memory_order_relaxed)) {
    }
}

}  // namespace band3::ha
