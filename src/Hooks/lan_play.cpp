#include "src/Net/lan_play.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/types.h>
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include "generated/band3_init.h"
#include "src/Content/profiles.h"
#include "src/Hooks/band_size.h"
#include "src/Hooks/song_pause.h"
#include "src/Net/liveless_join.h"
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/online_hooks.h"
#include "src/Render/native_view.h"
#include "src/settings.h"

// LAN Play's game side (src/Net/lan_play.h): what the game says of itself for
// its announcement (online, a song playing, the band's size, player 1's name,
// the port it plays on), and the join from the LAN list, which is Liveless's
// own, as Rooms' is: an invite to the host's game, the game going online first
// if it isn't. And the song time the clock channel publishes and follows, from
// Game::Poll's de-jitter.

extern "C" void __imp__DeJitter__NewMs(PPCContext& ctx, uint8_t* base);

namespace band3::lan {

GameInfo CurrentGameInfo() {
    GameInfo game;
    game.online = liveless_join::GameOnline();
    game.in_song = render::InSong();
    // 0 until band_size's first count, half a second after LAN Play starts
    game.players = static_cast<uint8_t>(std::clamp(band_size::Players(), 0, 4));
    game.max_players = 4;
    auto& profiles = profiles::Live();
    const std::optional<profiles::Profile> player1 =
        profiles.IsStarted() ? profiles.OnPad(0) : std::nullopt;
    game.name = player1 ? player1->name : settings::Username();
    game.liveless_port = online::LivelessPort();
    return game;
}

std::string Join(uint64_t session) {
    const std::optional<HostEntry> host = FindHost(session);
    if (!host) return "that game isn't on the LAN any more";
    // a join ends in an invite, which the game only takes while it's online
    if (!liveless_join::GameOnline()) {
        if (std::string error = online::GoOnline(); !error.empty()) return error;
    }
    liveless_join::ClearError();
    const uint16_t port = host->announcement.liveless_port;
    REXLOG_INFO("lan: joining {} at {}:{}", host->announcement.name, rooms::Ipv4Text(host->address),
                port);
    if (std::string error = liveless_join::Join(host->address, port, "lan"); !error.empty()) {
        return error;
    }
    NoteLanJoin(host->address, host->announcement.clock_port);
    return {};
}

}  // namespace band3::lan

namespace {

// TU5 addresses and offsets, from the design's stage 0 findings
// (docs/superpowers/specs/2026-11-18-lan-play-design.md) and rb3-xenon
constexpr uint32_t kTheGamePanel = 0x82E02604;      // GamePanel*
constexpr uint32_t kGamePanel_DeJitter = 0x124;     // DeJitter mDeJitter
constexpr uint32_t kTheProfileMgr = 0x82DFD818;     // ProfileMgr object
constexpr uint32_t kProfileMgr_ExtraVideoLag = 0x24;   // float, ms
constexpr uint32_t kProfileMgr_SyncOffset = 0x58;      // float mSyncOffset, ms
constexpr uint32_t kProfileMgr_SongToTaskMgr = 0x5C;   // float mSongToTaskMgrMs

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

float LoadFloat(uint8_t* base, uint32_t addr) { return std::bit_cast<float>(Load32(base, addr)); }

// A test-only drift: BAND3_TEST_LAN_DRIFT_PPM=<n>, read once and only under the
// test harness (test_port), runs this game's song clock n ppm fast from each
// song's audio start, as a second PC's sound device might; one PC's two games
// share a device, so they can't drift on their own. 0 when unset.
double TestDriftPpm() {
    static const double ppm = [] {
        const char* env = std::getenv("BAND3_TEST_LAN_DRIFT_PPM");
        if (!env || REXCVAR_GET(test_port) == 0) return 0.0;
        const double value = std::atof(env);
        REXLOG_INFO("lan: test drift: this game's song clock runs {} ppm fast", value);
        return value;
    }();
    return ppm;
}

// The drift's start: `in` at the song's audio start, forgotten while the song
// time is before its audio (each song's intro, and a restart's)
std::optional<double> g_drift_from_in;

}  // namespace

// The clock channel's song time (lan_play.h's SongFrame), and the correction a
// following LAN guest adds to it. Game::Poll hands its de-jitter `in` =
// Game::GetSongToTaskMgrMs + the audio's time each frame; the de-jitter's output
// is TaskMgr's seconds, which everything that moves with the song reads (tracks,
// judging, lyrics). `in` less GetSongToTaskMgrMs (ProfileMgr +0x5C less +0x24) is
// the audio's own time, which both games compare: the de-jitter's offset from
// `in` (up to ±16 ms, sticky) is each game's own. The session's audio lag is
// -(+0x5C + +0x58). The other DeJitters (GameTimePanel's, DeJitterPanel's) are
// told apart by `this`. The correction goes on the output, so the de-jitter's
// own state stays the game's and a jump takes effect at once; the follower takes
// `in` as it was, without it.
// float DeJitter::NewMs(this, float ms, float& raw_delta)
extern "C" REX_FUNC(DeJitter__NewMs) {
    const uint32_t panel = Load32(base, kTheGamePanel);
    double shift_ms = 0.0;
    if (panel && ctx.r3.u32 == panel + kGamePanel_DeJitter && band3::lan::Running()) {
        const int64_t now_us = band3::lan::NowUs();
        const float in = static_cast<float>(ctx.f1.f64);
        const float song_to_task_mgr = LoadFloat(base, kTheProfileMgr + kProfileMgr_SongToTaskMgr);
        const float extra_video = LoadFloat(base, kTheProfileMgr + kProfileMgr_ExtraVideoLag);
        const float sync_offset = LoadFloat(base, kTheProfileMgr + kProfileMgr_SyncOffset);
        const double song_ms = static_cast<double>(in) - (song_to_task_mgr - extra_video);
        const double audio_lag_ms = -(static_cast<double>(song_to_task_mgr) + sync_offset);
        // the intro runs on the game's own CPU timer: only the audio's time counts
        const bool playing = !band3::song_pause::Paused() && song_ms >= 0.0;
        double drift_ms = 0.0;
        if (const double ppm = TestDriftPpm(); ppm != 0.0) {
            if (song_ms < 0.0) {
                g_drift_from_in.reset();
            } else {
                if (!g_drift_from_in) g_drift_from_in = in;
                drift_ms = (in - *g_drift_from_in) * ppm * 1e-6;
            }
        }
        band3::lan::SongFrame(now_us, song_ms + drift_ms, playing, audio_lag_ms);
        shift_ms = drift_ms + band3::lan::Correction();
    }
    __imp__DeJitter__NewMs(ctx, base);
    // a float's result, as the game's own return would be rounded
    if (shift_ms != 0.0) {
        ctx.f1.f64 = static_cast<float>(static_cast<double>(static_cast<float>(ctx.f1.f64)) + shift_ms);
    }
}
