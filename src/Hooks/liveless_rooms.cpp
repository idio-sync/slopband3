#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xsocket.h>
#include <rex/types.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include "generated/band3_init.h"
#include "src/build_tag.h"
#include "src/Net/liveless_rooms.h"
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/local_address.h"
#include "src/Net/native_socket.h"
#include "src/Net/online.h"
#include "src/Net/online_hooks.h"
#include "src/settings.h"

// liveless_rooms.h's client, wired to the game: a code the server finds a
// game for becomes an invite to it (FakeInvite, as the harness's
// liveless_invite), a player joining this game gets a NAT punch from the
// game's own socket, and the overshell's Friends button opens the Rooms panel.

extern "C" void __imp__PlatformMgr__ShowFriendsUI(PPCContext& ctx, uint8_t* base);

namespace {

using band3::rooms::Ipv4Text;

band3::rooms::Client g_client;
std::atomic<bool> g_enabled{false};
// what Start connected with, for Connect to connect again; or why it couldn't
std::mutex g_mutex;
band3::rooms::Config g_config;
std::string g_start_error;

// 0 until the game first goes online
std::atomic<uint32_t> g_game_socket{0};
std::atomic<uint32_t> g_advertised{0};
std::atomic<bool> g_panel_requested{false};

rex::system::object_ref<rex::system::XSocket> GameSocket();

// A join made before the game went online (Join asked it to, GoOnline): the
// host's address waits here until the game's online socket opens, then a
// moment more for the overshell's register-online flow to finish, since the
// game only takes an invite once it's online.
constexpr auto kOnlineTimeout = std::chrono::seconds(30);
constexpr auto kOnlineSettle = std::chrono::seconds(2);
constexpr auto kOnlinePoll = std::chrono::milliseconds(250);
std::mutex g_waiting_mutex;
std::condition_variable g_waiting_cv;
uint32_t g_waiting_join = 0;  // network order; 0 for none
bool g_waiting_stop = false;
std::string g_waiting_error;
std::thread g_waiting_thread;

std::string Invite(uint32_t address) {
    return band3::online::FakeInvite(Ipv4Text(address), band3::online::kGamePort, false);
}

void WaitThenJoin() {
    std::unique_lock lock(g_waiting_mutex);
    const auto deadline = std::chrono::steady_clock::now() + kOnlineTimeout;
    while (!g_waiting_stop && !GameSocket() && std::chrono::steady_clock::now() < deadline) {
        g_waiting_cv.wait_for(lock, kOnlinePoll);
    }
    if (!g_waiting_stop && GameSocket()) {
        g_waiting_cv.wait_for(lock, kOnlineSettle, [] { return g_waiting_stop; });
    }
    const uint32_t address = g_waiting_join;
    g_waiting_join = 0;
    if (g_waiting_stop) return;
    if (!GameSocket()) {
        g_waiting_error = "the game didn't go online: check player 1's overshell (with Rock Band 3 "
                          "Deluxe, the slots must be the standard four), then join again";
        REXLOG_WARN("rooms: {}", g_waiting_error);
        return;
    }
    lock.unlock();
    REXLOG_INFO("rooms: the game is online, joining {}", Ipv4Text(address));
    if (std::string error = Invite(address); !error.empty()) {
        std::lock_guard relock(g_waiting_mutex);
        g_waiting_error = error;
    }
}

void StopWaiting() {
    {
        std::lock_guard lock(g_waiting_mutex);
        g_waiting_stop = true;
    }
    g_waiting_cv.notify_all();
    if (g_waiting_thread.joinable()) g_waiting_thread.join();
}

// a join: the game accepts an invite to the host's game, on RB3Enhanced's
// port (a Rooms server knows nothing of liveless_port); offline, once it's online
std::string JoinGame(uint32_t address) {
    if (GameSocket()) return Invite(address);
    std::lock_guard lock(g_waiting_mutex);
    if (g_waiting_stop) return "band3 is closing";
    g_waiting_error.clear();
    const bool running = g_waiting_join != 0;
    g_waiting_join = address;
    if (!running) {
        if (g_waiting_thread.joinable()) g_waiting_thread.join();
        g_waiting_thread = std::thread(WaitThenJoin);
    }
    REXLOG_INFO("rooms: joining {} once the game is online", Ipv4Text(address));
    return {};
}

// The game's online socket while it's open, null before the game goes online
// and again once it leaves Play on Xbox Live and closes it. The kernel's
// object table locks, so any thread asks.
rex::system::object_ref<rex::system::XSocket> GameSocket() {
    const uint32_t handle = g_game_socket;
    rex::system::KernelState* kernel = REX_KERNEL_STATE();
    if (handle == 0 || !kernel) return {};
    return kernel->object_table()->LookupObject<rex::system::XSocket>(handle);
}

// The host's side of a join, as RB3Enhanced's: four bytes from the game's
// socket to the joiner's address, so a router in front of this PC lets the
// joiner's packets in as answers. This thread sends on the socket Quazal
// polls; a datagram sent is all it shares with it.
void PunchTo(uint32_t address) {
    if (g_game_socket == 0) {
        REXLOG_INFO("rooms: NAT punch asked for before the game went online, skipped");
        return;
    }
    auto socket = GameSocket();
    if (!socket) {
        REXLOG_WARN("rooms: NAT punch to {}: the game's socket is gone", Ipv4Text(address));
        return;
    }
    static constexpr uint8_t kPunch[] = {'N', 'A', 'T', '!'};
    constexpr uint16_t kPort = band3::online::kGamePort;
    // SendTo takes the port in network order
    const uint16_t port = static_cast<uint16_t>((kPort >> 8) | (kPort << 8));
    if (band3::net::SendTo(socket->native_handle(), kPunch, sizeof(kPunch), address, port) < 0) {
        REXLOG_WARN("rooms: NAT punch to {}:{} failed, error {}", Ipv4Text(address), kPort,
                    band3::net::LastSocketError());
        return;
    }
    REXLOG_INFO("rooms: NAT punch sent to {}:{}", Ipv4Text(address), kPort);
}

band3::rooms::Callbacks MakeCallbacks() {
    band3::rooms::Callbacks callbacks;
    callbacks.on_join = JoinGame;
    callbacks.on_nat_punch = PunchTo;
    callbacks.log = [](const std::string& line) { REXLOG_INFO("{}", line); };
    return callbacks;
}

}  // namespace

namespace band3::rooms {

bool Enabled() { return g_enabled; }

Status GetStatus() {
    Status status;
    status.server = settings::Startup().liveless_rooms_server;
    if (g_enabled) {
        const ClientStatus client = g_client.GetStatus();
        status.state = client.state;
        status.code = client.code;
        status.public_ipv4 = client.public_ipv4;
        status.error = client.error;
        status.retry_in_s = client.retry_in_s;
        status.attempt = client.attempt;
        status.last_join_user = client.last_join_user;
        status.last_join_ipv4 = client.last_join_ipv4;
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_start_error.empty()) {
            status.state = State::kFailed;
            status.error = g_start_error;
        }
    }
    status.advertised_ipv4 = g_advertised;
    status.game_socket_seen = static_cast<bool>(GameSocket());
    {
        std::lock_guard lock(g_waiting_mutex);
        status.join_waiting_online = g_waiting_join != 0;
        status.join_error = g_waiting_error;
    }
    return status;
}

std::string Join(std::string code) {
    if (!g_enabled) return "Liveless Rooms isn't running";
    // a join ends in an invite, which the game only takes while it's online:
    // offline, the game goes online as the server looks the code up
    if (!GameSocket()) {
        if (std::string error = online::GoOnline(); !error.empty()) return error;
    }
    {
        std::lock_guard lock(g_waiting_mutex);
        g_waiting_error.clear();
    }
    return g_client.Join(std::move(code));
}

std::string Connect() {
    if (!g_enabled) return "Liveless Rooms isn't running";
    Config config;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_start_error.empty()) return g_start_error;
        config = g_config;
    }
    g_client.Start(std::move(config), MakeCallbacks());
    return {};
}

uint32_t PublicAddress() { return g_client.PublicAddress(); }

void NoteGameSocket(uint32_t guest_handle) {
    g_game_socket = guest_handle;
}

void NoteAdvertised(uint32_t ipv4) { g_advertised = ipv4; }

void Start() {
    const std::string server = settings::Startup().liveless_rooms_server;
    const std::string username = settings::Username();
    Config config;
    config.server = server;
    // the host as typed, which the login proof signs: the server checks it
    // against the address it was given, so the port stays out of it
    const auto endpoint = online::ParseEndpoint(server, kPort);
    std::string error;
    if (server.empty()) {
        error = "no liveless_rooms_server set: enter the Rooms server you'll use";
    } else if (endpoint) {
        config.host = endpoint->host;
        config.port = endpoint->port;
    } else {
        error = "liveless_rooms_server '" + server + "' isn't an address (host or host:port)";
    }
    config.gamertag = username.substr(0, 15);
    config.xuid = RoomsXuid(username);
    const auto local = net::ResolveIPv4(net::LocalAddress());
    config.local_ipv4 = local.empty() ? 0 : local.front();
    // which program and build logged in, as RB3Enhanced sends its own build: the
    // project's GitHub name first, so a server's operator can tell band3 apart
    // (and allow or refuse it) even when the hello's 47 characters cut the tag
    config.version = (std::string("idio-sync/band3 ") + BuildTag()).substr(0, 47);
    const std::string lang = REXCVAR_GET(lang);
    config.language = lang.empty() ? "eng" : lang;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_config = config;
        g_start_error = error;
    }
    g_enabled = true;
    if (!error.empty()) {
        REXLOG_ERROR("rooms: {}", error);
        return;
    }
    REXLOG_INFO("rooms: logging in to {} as {}, local address {}", server, config.gamertag,
                Ipv4Text(config.local_ipv4));
    g_client.Start(std::move(config), MakeCallbacks());
}

void Stop() {
    g_client.Stop();
    StopWaiting();
}

bool PanelRequested() { return g_panel_requested.exchange(false); }

void RequestPanel() { g_panel_requested = true; }

}  // namespace band3::rooms

// PlatformMgr::ShowFriendsUI(this, pad): the overshell's Friends button, which
// opens the guide's friends list for a player signed in to Live. There's no
// Live to have friends on; with Liveless Rooms on it opens the Rooms panel,
// where players find each other by code.
extern "C" REX_FUNC(PlatformMgr__ShowFriendsUI) {
    if (!band3::rooms::Enabled()) return __imp__PlatformMgr__ShowFriendsUI(ctx, base);
    REXLOG_INFO("rooms: the Friends button opens the Rooms panel");
    band3::rooms::RequestPanel();
    ctx.r3.u64 = 0;
}
