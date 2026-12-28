#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include "generated/band3_init.h"
#include "src/Game/Script.h"
#include "src/build_tag.h"
#include "src/Net/http_server.h"
#include "src/Net/lan_play.h"
#include "src/Net/liveless_join.h"
#include "src/Net/liveless_rooms.h"
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/local_address.h"
#include "src/Net/native_socket.h"
#include "src/Net/online.h"
#include "src/Render/native_view.h"
#include "src/Net/online_hooks.h"
#include "src/Net/port_mapping.h"
#include "src/Net/song_names.h"
#include "src/notices.h"
#include "src/settings.h"
#include "src/text_encoding.h"

// RB3 online without Xbox Live, as RB3Enhanced's xbox360_liveless.c has it on
// a console with Live blocked. RB3 goes online through Quazal, behind Live's
// secure gateway, as a player signed in to Live. For either GoCentral (Rock
// Central's online features) or Liveless (online play, liveless.cpp), these
// report players as signed in to Live and have Quazal skip the secure gateway
// and use plain sockets. GoCentral then sends Rock Central's addresses to the
// GoCentral server, and Liveless the game to join to the player's address.

extern "C" void __imp__Quazal__InetAddress__SetAddress(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Inet__UseSecureSockets(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Quazal__StepSequenceJob__SetStep(PPCContext& ctx, uint8_t* base);

namespace {

// StepSequenceJobStep's name, on the Xbox 360
constexpr uint32_t kStepName = 0x08;

// Play Online from player 1's overshell, for a join made while offline:
// the first local player in a slot asks to register online, the flow the menu
// option starts (OvershellSlot::AttemptRegisterOnline). With Rock Band 3
// Deluxe its option first refuses slots other than the standard four, "as it
// crashes others online" (_ark/ui/overshell/slot_states.dta,
// overshell_register_online, as of 2026-11), and so does this: the same
// checks and the same warning, opened in that player's overshell
// (kState_OptionsExtras is 45 and dxState_SlotsOnlineWarn 69119, from its
// config/macros.dta). Without Deluxe, $dx_instruments_slot_1 is unset (0).
constexpr char kGoOnlineScript[] = R"({if {exists overshell}
   {do
      ($band3_slot 0)
      {user_mgr foreach_local_user $band3_user
         {if {&& {! $band3_slot} {$band3_user is_participating}}
            {set $band3_slot {overshell get_slot $band3_user}}}}
      {if $band3_slot
         {if_else {== $dx_instruments_slot_1 0}
            {$band3_slot attempt_register_online}
            {if_else
               {&&
                  {dx_array_eq $dx_instruments_slot_1 (guitar real_guitar keys)}
                  {dx_array_eq $dx_instruments_slot_2 (drum)}
                  {dx_array_eq $dx_instruments_slot_3 (vocals)}
                  {dx_array_eq $dx_instruments_slot_4 (guitar real_guitar keys)}
                  {! $dx_linear_join_order}}
               {if_else $dx_slot_restart_required
                  {dx_passive_messenger os_slot_options_warn}
                  {$band3_slot attempt_register_online}}
               {do
                  {set $in_dx_settings TRUE}
                  {set $this_state 69119}
                  {$band3_slot show_state 45}}}}}}})";

bool g_live = false;
bool g_gocentral = false;
bool g_liveless = false;
// names in guest memory for Quazal::InetAddress::SetAddress: the GoCentral
// server, and the Liveless game to join, which an invite (SetLivelessJoin)
// changes while the game runs
uint32_t g_gocentral_server = 0;
std::atomic<uint32_t> g_liveless_join{0};
std::atomic<uint16_t> g_liveless_join_port{band3::online::kGamePort};
uint16_t g_liveless_port = band3::online::kGamePort;
uint32_t g_liveless_external = 0;

std::string_view GuestString(uint8_t* base, uint32_t address, size_t max = 256) {
    if (!address) return {};
    const char* s = reinterpret_cast<const char*>(base + address);
    return {s, strnlen(s, max)};
}

uint32_t GuestCopy(const std::string& text) {
    auto* memory = rex::system::kernel_memory();
    const auto size = static_cast<uint32_t>(text.size() + 1);
    const uint32_t address = memory->SystemHeapAlloc(size, 4);
    if (address) std::memcpy(memory->virtual_membase() + address, text.c_str(), size);
    return address;
}

// The search's game, liveless_connect's (or the last invite's): unless it's
// this game, as a host searching finds itself, this game is joining another's
// band, so LAN Play stops announcing it
void NoteSearchJoin(std::string_view host) {
    const uint16_t port = g_liveless_join_port;
    if (band3::online::IsThisGame(host, port, g_liveless_port, g_liveless_external)) return;
    band3::lan::NoteJoinedOther(band3::online::ParseIpv4(host).value_or(0));
}

std::string Ipv4(uint32_t address) {
    // network order
    return std::to_string(address & 0xFF) + "." + std::to_string((address >> 8) & 0xFF) + "." +
           std::to_string((address >> 16) & 0xFF) + "." + std::to_string(address >> 24);
}

// A banner in the game when a server it's set to use is skipped for player
// 1's name: the log alone goes unread, and the game then plays offline,
// keeping its scores to itself
void NotOnline(std::string_view service) {
    const std::string name(service);
    const std::string& profile = band3::settings::Username();
    const std::string why = profile.find_first_not_of(' ') == std::string::npos
                                ? "Player 1's profile has no name"
                                : "Player 1's profile is named \"" + profile + "\"";
    band3::notices::Post({.key = name + " off",
                          .title = name + ": not signed in",
                          .line = why + ". Rename it under Settings > Game > Profile, then restart band3: " + name +
                                  " signs in with that name."});
}

bool StartGoCentral() {
    const auto& startup = band3::settings::Startup();
    if (!startup.gocentral) return false;
    if (!band3::online::IsOwnAccountName(band3::settings::Username())) {
        REXLOG_ERROR("gocentral: not connecting as '{}': set username to a name of your own "
                     "first, it's your account on GoCentral", band3::settings::Username());
        NotOnline("GoCentral");
        return false;
    }
    // band3's own server by default; an empty setting means none (RBEnhanced's
    // are for RB3Enhanced on consoles and the emulators they approve)
    const std::string& address = startup.gocentral_address;
    if (address.empty()) {
        REXLOG_ERROR("gocentral: no gocentral_address set: enter the GoCentral server you'll use");
        band3::notices::Post({.key = "gocentral off",
                              .title = "GoCentral: not signed in",
                              .line = "No GoCentral server is set. Type one in under Settings > Online > "
                                      "GoCentral server, then restart band3."});
        return false;
    }
    g_gocentral_server = GuestCopy(address);
    if (!g_gocentral_server) return false;
    REXLOG_INFO("gocentral: Rock Central goes to {}, as {}", address, band3::settings::Username());
    return true;
}

bool StartLiveless() {
    const auto& startup = band3::settings::Startup();
    if (!startup.liveless) return false;
    const auto join = band3::online::ParseJoinAddress(
        startup.liveless_connect, static_cast<uint16_t>(startup.liveless_port));
    if (!join) {
        REXLOG_ERROR("liveless: liveless_connect '{}' isn't an address (host or host:port)",
                     startup.liveless_connect);
        return false;
    }
    g_liveless_join = GuestCopy(join->host);
    if (!g_liveless_join) return false;
    g_liveless_join_port = join->port;
    g_liveless_port = static_cast<uint16_t>(startup.liveless_port);
    // the address told to whoever joins: the setting's, or this PC's on the
    // local network
    std::string external = startup.liveless_external_ip;
    if (external.empty()) external = band3::net::LocalAddress();
    const auto found = band3::net::ResolveIPv4(external);
    g_liveless_external = found.empty() ? 0 : found.front();
    REXLOG_INFO("liveless: playing online on port {} as {}, joining {}:{}", g_liveless_port,
                g_liveless_external ? Ipv4(g_liveless_external) : std::string("(no address)"),
                join->host, join->port);
    return true;
}

// Liveless Rooms only finds the game for Liveless to join, and logs in with
// username, which the server then keeps as that player's, as GoCentral does
void StartLivelessRooms() {
    if (!band3::settings::Startup().liveless_rooms) return;
    if (!g_liveless) {
        REXLOG_ERROR("rooms: liveless_rooms needs liveless = true");
        return;
    }
    if (!band3::online::IsOwnAccountName(band3::settings::Username())) {
        REXLOG_ERROR("rooms: not connecting as '{}': set username to a name of your own "
                     "first, it's your account on the Liveless Rooms server",
                     band3::settings::Username());
        NotOnline("Liveless Rooms");
        return;
    }
    band3::rooms::Start();
}

// Liveless players reach this game on liveless_port, so the router is asked
// to forward it here while the game is online, as RB3Enhanced does; at start
// it's only asked its public address (port_mapping.h). Under the test harness
// only the overrides' mock is asked, never the real router.
void StartPortMapping() {
    const auto& startup = band3::settings::Startup();
    if (!g_liveless || !startup.liveless_port_mapping) return;
    band3::port_mapping::Config config;
    config.port = g_liveless_port;
    config.gateway = startup.liveless_gateway;
    config.upnp_url = startup.liveless_upnp_url;
    config.harness = REXCVAR_GET(test_port) != 0;
    band3::port_mapping::Start(config);
}

// Song names for the GoCentral server's status page (song_names.h): to the
// band3-rooms at gocentral_address's host, on the Rooms port, whatever
// liveless_rooms_server says (that's for finding games, and needn't be on)
std::atomic<bool> g_song_names{false};
std::mutex g_song_mutex;
band3::rooms::SongName g_song;

void StartSongNames() {
    const auto& startup = band3::settings::Startup();
    if (!startup.gocentral_song_names) return;
    const auto endpoint = band3::online::ParseEndpoint(startup.gocentral_address, band3::rooms::kPort);
    if (!endpoint || endpoint->host.empty()) return;
    band3::song_names::Start(endpoint->host, band3::rooms::kPort, band3::rooms::HelloVersion(band3::BuildTag()),
                             [](const std::string& line) { REXLOG_INFO("{}", line); });
    g_song_names = true;
    REXLOG_INFO("gocentral: the titles of songs with scores go to {}:{} for its status page",
                endpoint->host, band3::rooms::kPort);
}

}  // namespace

namespace band3::online {

bool SongNamesOn() { return g_song_names; }

void NoteSong(int32_t id, const std::string& title, const std::string& artist) {
    if (!g_song_names) return;
    std::lock_guard lock(g_song_mutex);
    g_song = id > 0 ? rooms::SongName{static_cast<uint32_t>(id), text::AsUtf8(title), text::AsUtf8(artist)}
                    : rooms::SongName{};
}

void ScoresUploading() {
    if (!g_song_names) return;
    rooms::SongName song;
    {
        std::lock_guard lock(g_song_mutex);
        song = g_song;
    }
    if (song.song_id) song_names::Add(std::move(song));
}

void Start() {
    g_gocentral = StartGoCentral();
    if (g_gocentral) StartSongNames();
    g_liveless = StartLiveless();
    g_live = g_gocentral || g_liveless;
    StartPortMapping();
    StartLivelessRooms();
    // LAN Play needs no server: Liveless alone
    if (g_liveless) lan::Start(lan::CurrentGameInfo);
}

void Stop() {
    // first: its thread asks whether the game is online, which needs the kernel
    lan::Stop();
    rooms::Stop();
    // after Rooms, whose thread starts joins
    liveless_join::Stop();
    port_mapping::Stop();
}

bool LiveSpoofed() { return g_live; }
bool GoCentral() { return g_gocentral; }
bool Liveless() { return g_liveless; }
uint16_t LivelessJoinPort() { return g_liveless_join_port; }
uint16_t LivelessPort() { return g_liveless_port; }
uint32_t LivelessExternalAddress() { return g_liveless_external; }

uint32_t KnownPublicAddress(const char** source) {
    const char* from = nullptr;
    uint32_t address = 0;
    if (!band3::settings::Startup().liveless_external_ip.empty()) {
        address = g_liveless_external;
        from = "setting";
    } else if (const uint32_t rooms = rooms::PublicAddress()) {
        address = rooms;
        from = "rooms server";
    } else if (const uint32_t mapped = port_mapping::ExternalAddress()) {
        address = mapped;
        from = "port mapping";
    }
    if (source) *source = from;
    return address;
}

bool SetLivelessJoin(const std::string& host, uint16_t port) {
    // the old name stays allocated: Quazal may be looking it up as it changes
    const uint32_t name = GuestCopy(host);
    if (!name) return false;
    g_liveless_join_port = port;
    g_liveless_join = name;
    REXLOG_INFO("liveless: the game to join is now {}:{}", host, port);
    return true;
}

std::string GoOnline() {
    if (!g_liveless) return "liveless is off";
    if (band3::render::InSong()) return "finish the song first: joins work from the menus";
    if (!band3::http::RunOnGameThreadAndWait([](PPCContext& ctx, uint8_t* base) {
            band3::RunScript(ctx, base, kGoOnlineScript);
        })) {
        return "the game didn't answer: try again from the menus";
    }
    REXLOG_INFO("liveless: taking the game online, as Play Online in player 1's overshell");
    return {};
}

}  // namespace band3::online

// Quazal::InetAddress::SetAddress(InetAddress*, const char* host): where Quazal
// looks up each address it connects to by name
extern "C" REX_FUNC(Quazal__InetAddress__SetAddress) {
    const auto host = GuestString(base, ctx.r4.u32);
    if (g_gocentral && band3::online::IsRockCentralHost(host)) {
        REXLOG_INFO("gocentral: {} -> {}", host, GuestString(base, g_gocentral_server));
        ctx.r4.u64 = g_gocentral_server;
    } else if (g_liveless && host == band3::online::kJoinStandInName) {
        const uint32_t join = g_liveless_join;
        const auto name = GuestString(base, join);
        REXLOG_INFO("liveless: joining {}", name);
        NoteSearchJoin(name);
        ctx.r4.u64 = join;
    }
    __imp__Quazal__InetAddress__SetAddress(ctx, base);
}

// Quazal's packets go unsigned, as GoCentral and RB3Enhanced's take them
extern "C" REX_FUNC(Inet__UseSecureSockets) {
    if (g_live) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__Inet__UseSecureSockets(ctx, base);
}

// Quazal's jobs (its logins among them) step through these: how far one got
extern "C" REX_FUNC(Quazal__StepSequenceJob__SetStep) {
    if (REXCVAR_GET(log_net_calls) && ctx.r4.u32) {
        const auto name = GuestString(base, REX_LOAD_U32(ctx.r4.u32 + kStepName), 128);
        if (!name.empty()) REXLOG_INFO("online: Quazal job step {}", name);
    }
    __imp__Quazal__StepSequenceJob__SetStep(ctx, base);
}

// Quazal::XboxClient::Login2 reads whether to bypass the secure gateway into
// r11 (lbz r11 at 0x82A88268); RB3Enhanced makes it li r11,1
void GoCentralBypassSecureGateway(PPCRegister& r11) {
    if (g_live) r11.u64 = 1;
}

// RockCentralGateway::Poll only logs in once a flag it reads into r11 (lbz at
// 0x824F7170) is set, which needs Xbox Live; with GoCentral it logs in
// regardless, as RB3Enhanced's nop of the beq after it
void GoCentralRockCentralLogin(PPCRegister& r11) {
    if (g_gocentral) r11.u64 = 1;
}

// Players signed in count as signed in to Live while this is on, which RB3
// wants before it goes online: src/Hooks/profile_xam.cpp answers the sign-in
// calls, through LiveSpoofed.

// XUserCheckPrivilege(user, privilege, BOOL* result): online play, voice,
// content from others all allowed, as RB3Enhanced has it (it calls XAM's
// export through this guest wrapper)
extern "C" void __imp__XUserCheckPrivilege(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(XUserCheckPrivilege) {
    if (g_live && ctx.r5.u32) {
        REX_STORE_U32(ctx.r5.u32, 1);
        ctx.r3.u64 = 0;
        return;
    }
    __imp__XUserCheckPrivilege(ctx, base);
}
