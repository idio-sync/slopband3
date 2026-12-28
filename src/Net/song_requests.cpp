#include "song_requests.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "album_art.h"
#include "broadcast_addresses.h"
#include "http_game.h"
#include "http_request.h"
#include "http_server.h"
#include "native_socket.h"
#include "song_downloads.h"
#include "web_client.h"
#include "src/Launcher/config_file.h"
#include "src/Test/game_state.h"
#include "src/config.h"
#include "src/settings.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace band3::requests {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t kNoSocket = INVALID_SOCKET;
void CloseSocket(socket_t s) { closesocket(s); }
#else
using socket_t = int;
constexpr socket_t kNoSocket = -1;
void CloseSocket(socket_t s) { close(s); }
#endif

// discovery: unpaired, at launch and then this often; while the settings show
// the requests' rows, more often; paired, only while the bot doesn't answer
// (it may have a new address)
constexpr auto kDiscoverUnpaired = 5min;
constexpr auto kDiscoverLooking = 10s;
constexpr auto kDiscoverLost = 60s;
// the settings are taken to have closed this long after their last Look,
// and a pairing waiting for its code stops
constexpr auto kLookFor = 15s;
constexpr auto kPairPoll = 2s;
constexpr auto kPoll = 60s;
// the song list is read from the game again at most this often
constexpr auto kLibraryEvery = 5min;
// a status the bot didn't take is tried again after this
constexpr int64_t kStatusRetryMs = 10000;
// each call to the bot
constexpr int kTimeoutMs = 10000;
// polls in a row while the bot has a full page each time
constexpr int kMaxPages = 20;
// the game's song list, read a chunk a frame
constexpr size_t kChunk = 100;
constexpr const char* kCursorFile = "band3_requests.json";

int64_t NowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// what's known of each request being followed, beyond what's kept on disk
struct Progress {
    std::optional<State> sent;
    int64_t sent_at_ms = 0;
    int64_t retry_at_ms = 0;
    int64_t received = 0;
    int64_t total = 0;
    // RhythmVerse has yet to say what song it is: queued until it's asked again
    bool look_up = false;
};

struct Pairing {
    Status::Pairing state = Status::Pairing::kIdle;
    Bot bot;
    std::string pair_id;
    std::string code;
    std::string error;
    Clock::time_point expires{};
    Clock::time_point next_poll{};
    // Pair asked for it; the thread starts it
    bool start = false;
};

// leaked, so a thread still running as band3 closes never touches a
// destroyed object
struct State_ {
    std::mutex mutex;
    fs::path config_path;
    bool running = false;
    std::atomic<bool> stopping{false};
    std::atomic<bool> game_started{false};
    Clock::time_point look_until{};
    bool discover_now = true;
    std::map<std::string, FoundBot> bots;
    Pairing pairing;

    std::string bot_name;
    int64_t last_contact = 0;
    std::string last_error;
    bool dropped = false;
    bool unreachable = false;

    Cursor cursor;
    bool cursor_loaded = false;
    std::map<int64_t, Progress> progress;
    // RhythmVerse not answering: how many times in a row, and when to ask again
    int look_up_failures = 0;
    int64_t look_up_at_ms = 0;

    std::vector<int32_t> library_ids;
    std::vector<LibrarySong> library;
    std::string library_hash;
    std::optional<Clock::time_point> library_read;
    int64_t library_sent = 0;
    std::set<std::string> art_tried;
    size_t art_sent = 0;

    uint64_t generation = 0;
    Clock::time_point next_poll{};
};

State_& TheState() {
    static State_* state = new State_;
    return *state;
}

std::string Describe(const web::Reply& reply) {
    if (!reply.error.empty()) return reply.error;
    return "it answered " + std::to_string(reply.status);
}

// settings to band3.toml, and into the cvars, as the thread changes them; the
// state's mutex not held
void SaveSettings(std::initializer_list<std::pair<const char*, std::string>> values) {
    auto& state = TheState();
    fs::path config_path;
    {
        std::lock_guard lock(state.mutex);
        config_path = state.config_path;
    }
    std::vector<launcher::ConfigEdit> edits;
    for (const auto& [name, value] : values) {
        rex::cvar::SetFlagByName(name, value);
        edits.push_back({name, value.empty() ? std::nullopt : std::optional<launcher::ConfigValue>(value)});
    }
    if (!config_path.empty()) {
        const launcher::SaveResult result = launcher::SaveConfigFile(config_path, edits);
        if (!result.ok) {
            REXLOG_WARN("Song requests: couldn't save the pairing to {}: {}", rex::string::PathToUTF8(config_path),
                        result.error);
        }
    }
    std::lock_guard lock(state.mutex);
    state.generation++;
}

std::string GameId() {
    std::string id = REXCVAR_GET(requests_game_id);
    if (!id.empty()) return id;
    std::random_device random;
    uint8_t bytes[16];
    for (uint8_t& b : bytes) b = static_cast<uint8_t>(random());
    id = FormatUuid(bytes);
    SaveSettings({{"requests_game_id", id}});
    return id;
}

std::string GameName() {
    const std::string name = REXCVAR_GET(username);
    return name.empty() ? std::string("band3") : name;
}

// ---- band3_requests.json

fs::path CursorPath() { return UserDataRoot() / kCursorFile; }

// the state's mutex held
void LoadCursor(State_& state) {
    if (state.cursor_loaded) return;
    state.cursor_loaded = true;
    std::ifstream file(CursorPath(), std::ios::binary);
    if (!file) return;
    std::ostringstream text;
    text << file.rdbuf();
    state.cursor = ParseCursor(text.str());
}

// the state's mutex held; writes are small, and one at a time
void SaveCursor(State_& state) {
    const fs::path path = CursorPath();
    fs::path temp = path;
    temp += ".partial";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << FormatCursor(state.cursor);
        if (!file) {
            REXLOG_WARN("Song requests: couldn't write {}", rex::string::PathToUTF8(temp));
            return;
        }
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) REXLOG_WARN("Song requests: couldn't write {}: {}", rex::string::PathToUTF8(path), ec.message());
}

// the cursor is for one bot: another starts again from its first request.
// The state's mutex held.
void CursorFor(State_& state, const std::string& bot_id, const std::string& name) {
    LoadCursor(state);
    if (state.cursor.bot_id != bot_id) {
        state.cursor = Cursor{};
        state.cursor.bot_id = bot_id;
        state.cursor.name = name;
        state.progress.clear();
        SaveCursor(state);
    } else if (!name.empty() && state.cursor.name != name) {
        state.cursor.name = name;
        SaveCursor(state);
    }
}

// ---- calls to the bot

web::Reply Call(std::string_view method, const std::string& url, std::vector<std::string> headers,
                std::string_view body = {}) {
    const std::string token = REXCVAR_GET(requests_token);
    if (!token.empty()) headers.push_back("Authorization: Bearer " + token);
    web::Call call;
    call.method = method;
    call.url = url;
    call.headers = std::move(headers);
    call.body = body;
    call.timeout_ms = kTimeoutMs;
    return web::Send(call);
}

// the bot no longer knows this game: the token goes, and the settings say so
void Dropped() {
    auto& state = TheState();
    REXLOG_WARN("Song requests: the bot doesn't know this game any more (unpaired in Discord?), "
                "so band3 has forgotten its token; pair again in Settings > Other Apps");
    SaveSettings({{"requests_token", ""}});
    std::lock_guard lock(state.mutex);
    state.dropped = true;
    state.last_error = "The bot doesn't know this game any more (unpaired in Discord?). Pair again.";
}

// a call that got an answer: the bot's there
void Reached() {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    state.last_contact = NowSeconds();
    state.unreachable = false;
}

// a call that didn't: look for the bot at a new address
void Unreached(const std::string& error) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!state.unreachable) REXLOG_WARN("Song requests: couldn't reach the bot: {}", error);
    state.last_error = "Couldn't reach the bot: " + error;
    state.unreachable = true;
    state.discover_now = true;
}

// ---- discovery

// this PC's subnet's broadcast address, guessed as a /24 from the address the
// default route leaves from, as the Stage Kits' discovery does; 0 for none
uint32_t SubnetBroadcast() {
    socket_t probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (probe == kNoSocket) return 0;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(80);
    inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
    uint32_t address = 0;
    if (connect(probe, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0) {
        sockaddr_in local{};
        socklen_t size = sizeof(local);
        if (getsockname(probe, reinterpret_cast<sockaddr*>(&local), &size) == 0) {
            address = local.sin_addr.s_addr | htonl(0xFF);
        }
    }
    CloseSocket(probe);
    return address;
}

// where the discovery goes: this PC (a bot running here), and the network's
// broadcasts, but not under the test harness (test_port), which keeps to
// tools/requests_bot_mock.py on this PC
std::vector<uint32_t> DiscoveryAddresses() {
    std::vector<uint32_t> out{htonl(INADDR_LOOPBACK)};
    if (REXCVAR_GET(test_port) != 0) return out;
    auto add = [&out](uint32_t to) {
        if (to && std::ranges::find(out, to) == out.end()) out.push_back(to);
    };
    add(INADDR_BROADCAST);
    add(SubnetBroadcast());
    for (const uint32_t other : net::OtherNetworkBroadcasts()) add(other);
    return out;
}

socket_t OpenUdp() {
    socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return s;
    int broadcast = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcast), sizeof(broadcast));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        CloseSocket(s);
        return kNoSocket;
    }
    return s;
}

void Discover(socket_t s) {
    const std::string packet = DiscoveryPacket(GameId());
    for (const uint32_t to : DiscoveryAddresses()) {
        net::SendTo(static_cast<uint64_t>(s), reinterpret_cast<const uint8_t*>(packet.data()), packet.size(), to,
                    htons(kDiscoveryPort));
    }
}

// the answers waiting, waiting up to wait_ms for the first
void Receive(socket_t s, int wait_ms) {
    auto& state = TheState();
    uint8_t buffer[2048];
    for (int i = 0; i < 16; i++) {
        uint32_t address = 0;
        uint16_t port = 0;
        const int size = net::ReceiveFrom(static_cast<uint64_t>(s), buffer, sizeof(buffer), address, port, wait_ms);
        if (size < 0) return;
        wait_ms = 0;
        const auto bot = ParseDiscoveryReply(
            std::string_view(reinterpret_cast<const char*>(buffer), static_cast<size_t>(size)));
        if (!bot) continue;
        const std::string paired_id = REXCVAR_GET(requests_bot_id);
        const std::string server = REXCVAR_GET(requests_server);
        bool moved = false;
        {
            std::lock_guard lock(state.mutex);
            const bool known = state.bots.contains(bot->bot_id);
            state.bots[bot->bot_id] = FoundBot{*bot, NowSeconds()};
            if (!known) REXLOG_INFO("Song requests: found the bot {} at {}", bot->name, bot->url);
            if (bot->bot_id == paired_id) {
                state.bot_name = bot->name;
                // the paired bot at a new address (its container got a new IP)
                moved = state.unreachable && !REXCVAR_GET(requests_token).empty() &&
                        NormalizeServer(server) != bot->url;
            }
        }
        if (moved) {
            REXLOG_INFO("Song requests: the paired bot moved to {}", bot->url);
            SaveSettings({{"requests_server", bot->url}});
            std::lock_guard lock(state.mutex);
            state.unreachable = false;
            state.next_poll = Clock::now();
        }
    }
}

// ---- pairing

void PairingStep() {
    auto& state = TheState();
    Pairing pairing;
    {
        std::lock_guard lock(state.mutex);
        const auto now = Clock::now();
        auto& p = state.pairing;
        const bool going = p.start || p.state == Status::Pairing::kStarting || p.state == Status::Pairing::kWaiting;
        if (!going) return;
        if (now > state.look_until) {
            // the settings closed: the code isn't showing any more
            p = Pairing{};
            p.state = Status::Pairing::kIdle;
            REXLOG_INFO("Song requests: pairing stopped, as the settings closed");
            return;
        }
        if (p.state == Status::Pairing::kWaiting && now > p.expires) {
            p.state = Status::Pairing::kExpired;
            return;
        }
        if (!p.start && (p.state != Status::Pairing::kWaiting || now < p.next_poll)) return;
        pairing = p;
        p.start = false;
        if (pairing.start) p.state = Status::Pairing::kStarting;
        p.next_poll = now + kPairPoll;
    }
    const std::vector<std::string> json = {"Content-Type: application/json"};
    if (pairing.start) {
        const std::string url = pairing.bot.url + "/api/v1/pair/start";
        const std::string body = PairStartBody(GameId(), GameName());
        web::Call call;
        call.method = "POST";
        call.url = url;
        call.headers = json;
        call.body = body;
        call.timeout_ms = kTimeoutMs;
        const web::Reply reply = web::Send(call);
        std::lock_guard lock(state.mutex);
        auto& p = state.pairing;
        if (p.state != Status::Pairing::kStarting || p.bot.bot_id != pairing.bot.bot_id) return;  // cancelled
        const auto start = reply.status == 200 ? ParsePairStart(reply.body) : std::nullopt;
        if (start) {
            p.state = Status::Pairing::kWaiting;
            p.pair_id = start->pair_id;
            p.code = start->code;
            p.expires = Clock::now() + std::chrono::seconds(start->expires_in);
            p.next_poll = Clock::now() + kPairPoll;
            REXLOG_INFO("Song requests: type /pair {} in Discord to pair with {}", p.code, p.bot.name);
        } else {
            p.state = Status::Pairing::kFailed;
            p.error = reply.status == 429 ? "This game already has codes waiting at the bot. Try again in a few minutes."
                      : reply.status == 200 ? "The bot's answer wasn't one band3 can read."
                                            : "Couldn't ask the bot for a code: " + Describe(reply);
            REXLOG_WARN("Song requests: pairing with {} failed: {}", p.bot.name, p.error);
        }
        return;
    }

    const std::string url = pairing.bot.url + "/api/v1/pair/finish";
    const std::string body = PairFinishBody(pairing.pair_id);
    web::Call call;
    call.method = "POST";
    call.url = url;
    call.headers = json;
    call.body = body;
    call.timeout_ms = kTimeoutMs;
    const web::Reply reply = web::Send(call);
    // no answer this time: the next poll may get one
    if (reply.status == 0) return;
    const PairFinish finish = ParsePairFinish(reply.status, reply.body);
    if (finish.state == PairFinish::State::kWaiting) return;
    if (finish.state == PairFinish::State::kPaired) {
        const std::string bot_id = finish.bot_id.empty() ? pairing.bot.bot_id : finish.bot_id;
        const std::string name = finish.name.empty() ? pairing.bot.name : finish.name;
        SaveSettings({{"requests_server", pairing.bot.url}, {"requests_token", finish.token},
                      {"requests_bot_id", bot_id}});
        REXLOG_INFO("Song requests: paired with {} at {}", name, pairing.bot.url);
        std::lock_guard lock(state.mutex);
        auto& p = state.pairing;
        p = Pairing{};
        p.state = Status::Pairing::kPaired;
        p.bot = pairing.bot;
        p.bot.name = name;
        state.bot_name = name;
        state.dropped = false;
        state.last_error.clear();
        state.unreachable = false;
        state.next_poll = Clock::now();
        CursorFor(state, bot_id, name);
        return;
    }
    std::lock_guard lock(state.mutex);
    auto& p = state.pairing;
    if (p.pair_id != pairing.pair_id) return;
    if (finish.state == PairFinish::State::kExpired) {
        p.state = Status::Pairing::kExpired;
    } else {
        p.state = Status::Pairing::kFailed;
        p.error = "The bot's answer to the pairing: " + finish.error;
    }
    REXLOG_WARN("Song requests: pairing with {} didn't finish ({})", p.bot.name, PairingName(p.state));
}

// ---- the game's songs

// the song IDs of the songs in the game; nullopt while it's busy (in a song,
// or not getting to the job)
std::optional<std::vector<int32_t>> GameIds() {
    if (test::GameState::Get().Snapshot().in_game) return std::nullopt;
    std::vector<int32_t> ids;
    if (!http::RunOnGameThreadAndWait([&ids](PPCContext& ctx, uint8_t* base) {
            ids = http::game::RankedIds(ctx, base);
        })) {
        return std::nullopt;
    }
    return ids;
}

// what /list_songs and /song_details say of these songs, a chunk a frame
std::optional<std::vector<LibrarySong>> ReadLibrary(const std::vector<int32_t>& ids) {
    std::vector<LibrarySong> songs;
    songs.reserve(ids.size());
    for (size_t at = 0; at < ids.size(); at += kChunk) {
        if (TheState().stopping || test::GameState::Get().Snapshot().in_game) return std::nullopt;
        const std::vector<int32_t> chunk(ids.begin() + static_cast<std::ptrdiff_t>(at),
                                         ids.begin() + static_cast<std::ptrdiff_t>(std::min(at + kChunk, ids.size())));
        std::vector<std::pair<int32_t, http::SongInfo>> infos;
        std::vector<http::SongDetails> details;
        if (!http::RunOnGameThreadAndWait([&](PPCContext& ctx, uint8_t* base) {
                for (const int32_t id : chunk) {
                    if (auto song = http::game::Song(ctx, base, id)) infos.emplace_back(id, std::move(*song));
                }
                details = http::game::Details(ctx, base, chunk);
            })) {
            return std::nullopt;
        }
        std::map<std::string, const http::SongDetails*> by_name;
        for (const auto& d : details) by_name[d.shortname] = &d;
        for (auto& [id, info] : infos) {
            LibrarySong s;
            s.shortname = http::ToUtf8(info.shortname);
            s.song_id = id;
            s.title = http::ToUtf8(info.title);
            s.artist = http::ToUtf8(info.artist);
            s.album = http::ToUtf8(info.album);
            s.origin = info.origin;
            if (const auto it = by_name.find(info.shortname); it != by_name.end()) {
                const http::SongDetails& d = *it->second;
                s.genre = http::ToUtf8(d.genre);
                s.year = d.year;
                s.length_ms = d.length_ms;
                s.vocal_parts = d.vocal_parts;
                s.tiers = d.tiers;
                if (s.origin.empty()) s.origin = d.origin;
            }
            songs.push_back(std::move(s));
        }
    }
    return songs;
}

// the song list again, when the game's has changed and the last read is old
// enough; `ids` is the game's now
void RefreshLibrary(const std::vector<int32_t>& ids) {
    auto& state = TheState();
    {
        std::lock_guard lock(state.mutex);
        // none at all is the song manager not done loading
        if (ids.empty() || ids == state.library_ids) return;
        if (state.library_read && Clock::now() - *state.library_read < kLibraryEvery) return;
    }
    auto songs = ReadLibrary(ids);
    if (!songs) return;
    std::string hash = LibraryHash(*songs);
    std::lock_guard lock(state.mutex);
    REXLOG_INFO("Song requests: read the game's {} songs (library {})", songs->size(), hash.substr(0, 8));
    state.library_ids = ids;
    state.library = std::move(*songs);
    state.library_hash = std::move(hash);
    state.library_read = Clock::now();
}

void SendLibrary(const std::string& server) {
    auto& state = TheState();
    std::string body;
    size_t count = 0;
    {
        std::lock_guard lock(state.mutex);
        if (state.library_hash.empty()) return;
        body = LibraryBody(state.library, state.library_hash);
        count = state.library.size();
    }
    // plain JSON: band3 has no zlib of its own to gzip it with
    const web::Reply reply = Call("PUT", server + "/api/v1/library", {"Content-Type: application/json"}, body);
    if (reply.status == 401) return Dropped();
    if (reply.status == 0) return Unreached(Describe(reply));
    Reached();
    if (reply.status / 100 != 2) {
        REXLOG_WARN("Song requests: the bot didn't take the song list: {}", Describe(reply));
        return;
    }
    REXLOG_INFO("Song requests: sent the bot the song list ({} songs, {} KB)", count, body.size() / 1024);
    std::lock_guard lock(state.mutex);
    state.library_sent = NowSeconds();
}

void SendArt(const std::string& server, const std::vector<std::string>& wanted) {
    auto& state = TheState();
    for (const std::string& shortname : wanted) {
        if (state.stopping || test::GameState::Get().Snapshot().in_game) return;
        {
            std::lock_guard lock(state.mutex);
            const bool ours = std::ranges::any_of(state.library, [&](const LibrarySong& s) { return s.shortname == shortname; });
            // once a session each: a song without art would be asked for every time
            if (!ours || !state.art_tried.insert(shortname).second) continue;
        }
        std::optional<std::string> file;
        if (!http::RunOnGameThreadAndWait([&file, &shortname](PPCContext& ctx, uint8_t* base) {
                file = http::game::AlbumArtFile(ctx, base, shortname);
            })) {
            std::lock_guard lock(state.mutex);
            state.art_tried.erase(shortname);
            return;
        }
        const std::optional<http::Image> image = file ? http::DecodeXboxBitmap(*file) : std::nullopt;
        if (!image) continue;
        const std::string jpeg = http::EncodeJpeg(*image);
        const web::Reply reply = Call("PUT", ArtUrl(server, shortname), {"Content-Type: image/jpeg"}, jpeg);
        if (reply.status == 401) return Dropped();
        if (reply.status == 0) return Unreached(Describe(reply));
        if (reply.status / 100 == 2) {
            std::lock_guard lock(state.mutex);
            state.art_sent++;
        }
    }
}

// ---- requests

State StateOf(rhythmverse::QueueResult result) {
    using rhythmverse::QueueResult;
    switch (result) {
        case QueueResult::kQueued: return State::kQueued;
        case QueueResult::kUnreachable: return State::kQueued;  // asked again (LookUpAgainMs)
        case QueueResult::kHave: return State::kHave;
        case QueueResult::kNotHosted: return State::kNotHosted;
        case QueueResult::kNoFolder: return State::kNoFolder;
        case QueueResult::kUnknown:
        case QueueResult::kNoUpdate: break;
    }
    return State::kFailed;
}

// A request taken from the bot, one picked up again at the start, or one
// RhythmVerse didn't answer for. Its place in the state is the caller's to
// give, but that it's to be looked up again is noted here: while RhythmVerse
// isn't answering, no more are looked up until it's time to ask again.
Active Take(Active a) {
    auto& state = TheState();
    {
        std::lock_guard lock(state.mutex);
        Progress& p = state.progress[a.id];
        p.look_up = NowMs() < state.look_up_at_ms;
        if (p.look_up) {
            a.state = State::kQueued;
            return a;
        }
    }
    if (!rhythmverse::ValidFileId(a.file_id)) {
        a.state = State::kFailed;
        a.error = "not a RhythmVerse file ID";
        return a;
    }
    const rhythmverse::SongHint hint{a.title, a.artist};
    const rhythmverse::QueueResult result = rhythmverse::QueueDownload(a.file_id, false, &hint);
    a.state = StateOf(result);
    if (result == rhythmverse::QueueResult::kUnreachable) {
        std::lock_guard lock(state.mutex);
        state.progress[a.id].look_up = true;
        const int64_t wait = LookUpAgainMs(++state.look_up_failures);
        state.look_up_at_ms = NowMs() + wait;
        REXLOG_WARN("Song requests: request {} ({} - {}): RhythmVerse didn't answer, asking again in {} s",
                    a.id, a.artist, a.title, wait / 1000);
        return a;
    }
    {
        std::lock_guard lock(state.mutex);
        state.look_up_failures = 0;
    }
    if (result == rhythmverse::QueueResult::kUnknown) a.error = "RhythmVerse doesn't list this song";
    REXLOG_INFO("Song requests: request {} ({} - {}): {}", a.id, a.artist, a.title, StateName(a.state));
    return a;
}

// each followed request's state from its download (and the game's songs, for
// kInLibrary), sent to the bot as it changes
void Report(const std::string& server, const std::optional<std::vector<int32_t>>& game_ids) {
    auto& state = TheState();
    const std::vector<rhythmverse::Download> downloads = rhythmverse::Downloads();
    struct Send {
        int64_t id;
        State state;
        int64_t received, total;
        std::string error;
        bool last;  // nothing more to send after it
    };
    std::vector<Send> sends;
    const int64_t now = NowMs();
    {
        std::lock_guard lock(state.mutex);
        for (Active& a : state.cursor.active) {
            Progress& p = state.progress[a.id];
            // the state Take gave goes first (queued), then the download's
            if (p.sent && (a.state == State::kQueued || a.state == State::kDownloading)) {
                for (const auto& d : downloads) {
                    if (d.file_id != a.file_id) continue;
                    p.received = d.received;
                    p.total = d.total;
                    switch (d.state) {
                        case rhythmverse::Download::State::kQueued: a.state = State::kQueued; break;
                        case rhythmverse::Download::State::kDownloading: a.state = State::kDownloading; break;
                        case rhythmverse::Download::State::kDone:
                            a.state = State::kDone;
                            a.song_id = d.song_id;
                            break;
                        case rhythmverse::Download::State::kFailed:
                            a.state = State::kFailed;
                            a.error = d.error;
                            break;
                    }
                }
            }
            if (a.state == State::kDone && a.song_id && game_ids &&
                std::ranges::find(*game_ids, a.song_id) != game_ids->end()) {
                a.state = State::kInLibrary;
            }
            if (now < p.retry_at_ms || !ShouldSend(p.sent, p.sent_at_ms, a.state, now)) continue;
            const bool last = Finished(a.state) || (a.state == State::kDone && !a.song_id);
            sends.push_back({a.id, a.state, p.received, p.total, a.error, last});
        }
    }
    bool changed = false;
    for (const Send& s : sends) {
        const std::string body = StatusBody(s.state, s.received, s.total, s.error);
        const web::Reply reply =
            Call("POST", StatusUrl(server, s.id), {"Content-Type: application/json"}, body);
        if (reply.status == 401) return Dropped();
        std::lock_guard lock(state.mutex);
        Progress& p = state.progress[s.id];
        if (reply.status == 0 || reply.status >= 500) {
            p.retry_at_ms = now + kStatusRetryMs;
            continue;
        }
        p.sent = s.state;
        p.sent_at_ms = now;
        // a 404 is a request the bot doesn't have any more (cancelled): it's done with
        if (s.last || reply.status == 404) {
            std::erase_if(state.cursor.active, [&](const Active& a) { return a.id == s.id; });
            state.progress.erase(s.id);
        }
        changed = true;
    }
    if (changed) {
        std::lock_guard lock(state.mutex);
        SaveCursor(state);
    }
}

void PollOnce() {
    auto& state = TheState();
    const std::string server = NormalizeServer(REXCVAR_GET(requests_server));
    const std::string bot_id = REXCVAR_GET(requests_bot_id);
    const bool share = REXCVAR_GET(requests_share_library);
    if (server.empty()) return;

    // the songs in the game, when it isn't busy: the list, and kInLibrary
    const std::optional<std::vector<int32_t>> ids = GameIds();
    if (ids && share) RefreshLibrary(*ids);

    std::vector<Active> resumed;
    {
        std::lock_guard lock(state.mutex);
        CursorFor(state, bot_id, state.bot_name);
        // picked up from the last run: those that hadn't finished downloading go
        // again, and so do those RhythmVerse didn't answer for
        const bool look_up = NowMs() >= state.look_up_at_ms;
        for (Active& a : state.cursor.active) {
            const auto known = state.progress.find(a.id);
            const bool again = known == state.progress.end() ? a.state == State::kQueued || a.state == State::kDownloading
                                                             : look_up && known->second.look_up;
            if (again) resumed.push_back(a);
            state.progress.try_emplace(a.id);
        }
    }
    for (Active& a : resumed) {
        const Active taken = Take(a);
        std::lock_guard lock(state.mutex);
        for (Active& b : state.cursor.active) {
            if (b.id == a.id) b = taken;
        }
    }

    Poll poll;
    for (int page = 0; page < kMaxPages; page++) {
        int64_t since;
        std::string hash;
        {
            std::lock_guard lock(state.mutex);
            since = state.cursor.since;
            if (share) hash = state.library_hash;
        }
        // none for no list: libcurl leaves out a header with nothing after its colon anyway
        std::vector<std::string> headers;
        if (!hash.empty()) headers.push_back("X-Library-Hash: " + hash);
        const web::Reply reply = Call("GET", RequestsUrl(server, since), std::move(headers));
        if (reply.status == 401) return Dropped();
        if (reply.status == 0) return Unreached(Describe(reply));
        Reached();
        const auto parsed = reply.status == 200 ? ParsePoll(reply.body) : std::nullopt;
        if (!parsed) {
            std::lock_guard lock(state.mutex);
            state.last_error = reply.status == 200 ? "The bot's answer wasn't one band3 can read."
                                                   : "The bot answered " + std::to_string(reply.status) + ".";
            REXLOG_WARN("Song requests: asking for requests: {}", state.last_error);
            return;
        }
        {
            std::lock_guard lock(state.mutex);
            state.last_error.clear();
        }
        if (page == 0) {
            poll.want_library = parsed->want_library;
            poll.want_art = parsed->want_art;
        }
        for (const Request& r : parsed->requests) {
            {
                std::lock_guard lock(state.mutex);
                if (r.id <= state.cursor.since) continue;
            }
            Active request;
            request.id = r.id;
            request.file_id = r.file_id;
            request.title = r.title;
            request.artist = r.artist;
            const Active taken = Take(std::move(request));
            std::lock_guard lock(state.mutex);
            state.cursor.since = std::max(state.cursor.since, r.id);
            state.cursor.active.push_back(taken);
            state.progress.try_emplace(r.id);
            SaveCursor(state);
        }
        if (parsed->listed < kPollPage) break;
    }
    if (share && poll.want_library) SendLibrary(server);
    if (share && !poll.want_art.empty()) SendArt(server, poll.want_art);
    Report(server, ids);
}

void Run() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        REXLOG_WARN("Song requests: couldn't start Windows' networking");
        return;
    }
#endif
    auto& state = TheState();
    socket_t udp = OpenUdp();
    if (udp == kNoSocket) REXLOG_WARN("Song requests: couldn't open a UDP socket, so no bots will be found");
    Clock::time_point next_discovery{};
    bool was_enabled = false;
    std::string last_server;
    std::string last_token;
    while (!state.stopping) {
        const auto now = Clock::now();
        const bool enabled = REXCVAR_GET(requests_enabled);
        const std::string server = NormalizeServer(REXCVAR_GET(requests_server));
        const std::string token = REXCVAR_GET(requests_token);
        const bool paired = !server.empty() && !token.empty();
        bool looking;
        {
            std::lock_guard lock(state.mutex);
            looking = now < state.look_until;
            // turned on, or a pairing or an address set: at once
            if ((enabled && !was_enabled) || server != last_server || token != last_token) {
                state.discover_now = !paired;
                state.next_poll = now;
            }
            if (state.discover_now && (enabled || looking)) {
                next_discovery = now;
                state.discover_now = false;
            }
        }
        was_enabled = enabled;
        last_server = server;
        last_token = token;

        if (udp != kNoSocket && (enabled || looking) && now >= next_discovery) {
            Discover(udp);
            bool lost;
            {
                std::lock_guard lock(state.mutex);
                lost = state.unreachable;
            }
            next_discovery = now + (looking ? kDiscoverLooking : !paired ? kDiscoverUnpaired : lost ? kDiscoverLost : 24h);
        }
        if (udp != kNoSocket) {
            Receive(udp, 200);
        } else {
            std::this_thread::sleep_for(200ms);
        }
        PairingStep();

        if (!enabled || !paired || !state.game_started) continue;
        bool due;
        {
            std::lock_guard lock(state.mutex);
            due = Clock::now() >= state.next_poll;
            if (due) state.next_poll = Clock::now() + kPoll;
        }
        if (due) {
            PollOnce();
        } else {
            // downloads move on between polls: `downloading` goes every 2 s
            bool following;
            {
                std::lock_guard lock(state.mutex);
                following = !state.cursor.active.empty();
            }
            if (following) Report(server, std::nullopt);
        }
    }
    if (udp != kNoSocket) CloseSocket(udp);
#ifdef _WIN32
    WSACleanup();
#endif
}

}  // namespace

void Start(const fs::path& config_path) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    if (state.running || state.stopping) return;
    state.config_path = config_path;
    state.running = true;
    std::thread(Run).detach();
}

void GameStarted() { TheState().game_started = true; }

void Stop() { TheState().stopping = true; }

std::string_view PairingName(Status::Pairing pairing) {
    switch (pairing) {
        case Status::Pairing::kIdle: return "idle";
        case Status::Pairing::kStarting: return "starting";
        case Status::Pairing::kWaiting: return "waiting";
        case Status::Pairing::kPaired: return "paired";
        case Status::Pairing::kExpired: return "expired";
        case Status::Pairing::kFailed: return "failed";
    }
    return "idle";
}

Status Current() {
    auto& state = TheState();
    Status s;
    s.enabled = REXCVAR_GET(requests_enabled);
    s.server = NormalizeServer(REXCVAR_GET(requests_server));
    s.bot_id = REXCVAR_GET(requests_bot_id);
    s.paired = !s.server.empty() && !REXCVAR_GET(requests_token).empty();
    std::lock_guard lock(state.mutex);
    s.running = state.running;
    for (const auto& [id, bot] : state.bots) s.bots.push_back(bot);
    std::ranges::sort(s.bots, [](const FoundBot& a, const FoundBot& b) { return a.bot.name < b.bot.name; });
    s.pairing = state.pairing.state;
    s.pairing_bot = state.pairing.bot.name;
    s.code = state.pairing.code;
    s.pairing_error = state.pairing.error;
    s.bot_name = state.bot_name;
    if (s.bot_name.empty() && state.cursor.bot_id == s.bot_id) s.bot_name = state.cursor.name;
    s.last_contact = state.last_contact;
    s.last_error = state.last_error;
    s.dropped = state.dropped;
    s.since = state.cursor.since;
    s.active = state.cursor.active;
    s.library_songs = state.library.size();
    s.library_hash = state.library_hash;
    s.library_sent = state.library_sent;
    s.art_sent = state.art_sent;
    return s;
}

void Look(int seconds) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    const auto now = Clock::now();
    // the settings just opened: look at once
    if (now > state.look_until) state.discover_now = true;
    state.look_until = std::max(state.look_until, now + std::chrono::seconds(seconds));
}

std::string Pair(std::string_view bot_id, std::string_view url) {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    if (!state.running) return "Song requests haven't started";
    Bot bot;
    if (const auto it = state.bots.find(std::string(bot_id)); !bot_id.empty() && it != state.bots.end()) {
        bot = it->second.bot;
    } else if (bot_id.empty() && !NormalizeServer(url).empty()) {
        // its ID and name come with the pairing
        bot.url = NormalizeServer(url);
        bot.name = bot.url;
    } else {
        return bot_id.empty() ? "Not a bot address: http://host:port" : "That bot hasn't answered";
    }
    state.pairing = Pairing{};
    state.pairing.bot = bot;
    state.pairing.start = true;
    state.pairing.state = Status::Pairing::kStarting;
    state.look_until = std::max(state.look_until, Clock::now() + kLookFor);
    REXLOG_INFO("Song requests: pairing with {} at {}", bot.name, bot.url);
    return {};
}

void CancelPairing() {
    auto& state = TheState();
    std::lock_guard lock(state.mutex);
    state.pairing = Pairing{};
}

void Unpair() {
    auto& state = TheState();
    {
        std::lock_guard lock(state.mutex);
        state.pairing = Pairing{};
        state.dropped = false;
        state.unreachable = false;
        state.last_error.clear();
        state.bot_name.clear();
    }
    SaveSettings({{"requests_server", ""}, {"requests_token", ""}, {"requests_bot_id", ""}});
    REXLOG_INFO("Song requests: unpaired from the settings");
}

Saved SavedSettings() {
    auto& state = TheState();
    Saved saved;
    {
        std::lock_guard lock(state.mutex);
        saved.generation = state.generation;
    }
    saved.server = REXCVAR_GET(requests_server);
    saved.token = REXCVAR_GET(requests_token);
    saved.bot_id = REXCVAR_GET(requests_bot_id);
    saved.game_id = REXCVAR_GET(requests_game_id);
    return saved;
}

std::string StatusJson() {
    const Status s = Current();
    using http::JsonString;
    std::string out = "{\"running\":" + std::string(s.running ? "true" : "false") +
                      ",\"enabled\":" + (s.enabled ? "true" : "false") + ",\"paired\":" + (s.paired ? "true" : "false") +
                      ",\"server\":" + JsonString(s.server) + ",\"bot_id\":" + JsonString(s.bot_id) +
                      ",\"bot_name\":" + JsonString(s.bot_name) + ",\"bots\":[";
    for (size_t i = 0; i < s.bots.size(); i++) {
        const FoundBot& b = s.bots[i];
        if (i) out += ',';
        out += "{\"bot_id\":" + JsonString(b.bot.bot_id) + ",\"name\":" + JsonString(b.bot.name) +
               ",\"url\":" + JsonString(b.bot.url) + ",\"seen\":" + std::to_string(b.seen) + "}";
    }
    out += "],\"pairing\":" + JsonString(PairingName(s.pairing)) + ",\"code\":" + JsonString(s.code) +
           ",\"pairing_error\":" + JsonString(s.pairing_error) + ",\"last_contact\":" + std::to_string(s.last_contact) +
           ",\"last_error\":" + JsonString(s.last_error) + ",\"dropped\":" + (s.dropped ? "true" : "false") +
           ",\"since\":" + std::to_string(s.since) + ",\"active\":[";
    for (size_t i = 0; i < s.active.size(); i++) {
        const Active& a = s.active[i];
        if (i) out += ',';
        out += "{\"id\":" + std::to_string(a.id) + ",\"file_id\":" + JsonString(a.file_id) +
               ",\"state\":" + JsonString(StateName(a.state)) + ",\"error\":" + JsonString(a.error) + "}";
    }
    out += "],\"library_songs\":" + std::to_string(s.library_songs) + ",\"library_hash\":" + JsonString(s.library_hash) +
           ",\"library_sent\":" + std::to_string(s.library_sent) + ",\"art_sent\":" + std::to_string(s.art_sent) + "}";
    return out;
}

}  // namespace band3::requests
