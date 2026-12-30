#include "calibration.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <bit>
#include <cstdint>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include "src/Game/Script.h"
#include "src/Render/native_view.h"
#include "src/notices.h"

// The calibration is two floats in ProfileMgr, which the song's clock reads as
// it goes. A preset is set the way the game's own calibration screens and
// Rock Band 3 Deluxe's overshell set theirs, with the script handlers
// set_excess_video_lag and set_excess_audio_lag, which also push the options
// out and mark them for saving. The video goes first: the audio lag is worked
// out from the sync offset it sets. Then saveload_mgr autosave, as leaving the
// game's screens does: it saves when there's a reason to, and with band3's
// autosave off there isn't one (src/Hooks/autosave.cpp), so the change
// waits for the next save as the game's own would.
//
// Offsets are TU5's, as ProfileMgr::SetExcessVideoLag (0x825475C8) and the
// handlers in ProfileMgr::Handle (0x82549128) read them.

namespace band3::calibration {

namespace {

constexpr uint32_t kTheProfileMgr = 0x82DFD818;          // ProfileMgr object
constexpr uint32_t kProfileMgr_PlatformAudio = 0x1C;     // float
constexpr uint32_t kProfileMgr_PlatformVideo = 0x20;     // float
constexpr uint32_t kProfileMgr_SyncOffset = 0x58;        // float
constexpr uint32_t kProfileMgr_SongToTaskMgrMs = 0x5C;   // float
// BandUI, as rb3e_events.cpp reads it
constexpr uint32_t kTheBandUI = 0x82DFD2B0;
constexpr uint32_t kBandUI_CurrentScreen = 0x2C;  // UIScreen*
constexpr uint32_t kUIScreen_Name = 0x18;         // Symbol (char*)

// saveload_mgr autosave as Deluxe's DX_AUTOSAVE macro guards it: not until its
// warnings have been answered, nor with autoplay on, whose scores it keeps out
// of the save. The change is still marked, and goes with its next save.
constexpr const char* kSave =
    "{if_else {find_exists $syscfg dx_settings}"
    " {unless {|| {! $gotcha} {modifier_mgr is_modifier_active mod_auto_play}} {saveload_mgr autosave}}"
    " {saveload_mgr autosave}}";

struct Wanted {
    std::string name;
    Lag lag;
    // the game's calibration when it was picked: another one since then is the
    // player's newer choice. None before the game has read its options.
    std::optional<Lag> before;
    // it waited, so the player hears of it once it's done
    bool held = false;
};

std::mutex g_mutex;
Game g_game;
std::optional<Wanted> g_wanted;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}
float LoadFloat(uint8_t* base, uint32_t addr) { return std::bit_cast<float>(Load32(base, addr)); }

// the current screen's name, null between screens
const char* CurrentScreen(uint8_t* base) {
    const uint32_t screen = Load32(base, kTheBandUI + kBandUI_CurrentScreen);
    const uint32_t name = screen ? Load32(base, screen + kUIScreen_Name) : 0;
    return name ? rex::memory::GuestPtr<const char*>(base, name) : nullptr;
}

Raw ReadRaw(uint8_t* base) {
    return {.sync_offset = LoadFloat(base, kTheProfileMgr + kProfileMgr_SyncOffset),
            .song_offset = LoadFloat(base, kTheProfileMgr + kProfileMgr_SongToTaskMgrMs)};
}

void Apply(PPCContext& ctx, uint8_t* base, const Wanted& wanted, const Platform& platform) {
    // the handlers take the lags as the game shows them with its own latencies
    const Lag lag = Shown(wanted.lag, platform);
    if (!Sane(wanted.lag) || !Sane(lag)) {
        REXLOG_WARN("calibration: '{}' isn't a calibration ({} ms audio, {} ms video)", wanted.name, lag.audio,
                    lag.video);
        return;
    }
    RunScriptInMainDir(ctx, base,
                       std::format("{{do {{profile_mgr set_excess_video_lag {:.3f}}}"
                                   " {{profile_mgr set_excess_audio_lag {:.3f}}} {}}}",
                                   lag.video, lag.audio, kSave));
    const Lag now = ToLag(ReadRaw(base), platform);
    const bool done = Same(now, lag);
    if (done) {
        REXLOG_INFO("calibration: '{}' in use: {:.1f} ms audio, {:.1f} ms video", wanted.name, now.audio, now.video);
    } else {
        REXLOG_WARN("calibration: '{}' didn't take: the game has {:.1f} ms audio, {:.1f} ms video", wanted.name,
                    now.audio, now.video);
    }
    if (wanted.held && done) {
        notices::Post({.key = "calibration", .title = "Calibration", .line = "Now using '" + wanted.name + "'."});
    }
}

}  // namespace

void RunFrame(PPCContext& ctx, uint8_t* base) {
    // the main menu has shown: the game has read its saved options, which
    // would have replaced anything set before
    static bool ready = false;
    // between screens, as it was
    static bool calibrating = false;
    if (const char* screen = CurrentScreen(base)) {
        if (!ready && std::strcmp(screen, "main_hub_screen") == 0) ready = true;
        calibrating = IsCalibrationScreen(screen);
    }

    Game game;
    game.ready = ready;
    game.in_song = render::InSong();
    game.calibrating = calibrating;
    game.raw = ReadRaw(base);
    game.platform = {.audio = LoadFloat(base, kTheProfileMgr + kProfileMgr_PlatformAudio),
                     .video = LoadFloat(base, kTheProfileMgr + kProfileMgr_PlatformVideo)};

    std::optional<Wanted> wanted;
    {
        std::lock_guard lock(g_mutex);
        g_game = game;
        if (!g_wanted) return;
        if (HoldFor(game) != Hold::kNone) {
            g_wanted->held = true;
            return;
        }
        wanted = std::exchange(g_wanted, std::nullopt);
    }
    if (wanted->before && !Same(*wanted->before, game.Current())) {
        REXLOG_INFO("calibration: '{}' not set, as the calibration was changed since", wanted->name);
        notices::Post({.key = "calibration",
                       .title = "Calibration",
                       .line = "Changed since you picked '" + wanted->name + "', so it wasn't used."});
        return;
    }
    Apply(ctx, base, *wanted, game.platform);
    std::lock_guard lock(g_mutex);
    g_game.raw = ReadRaw(base);
}

Game Status() {
    std::lock_guard lock(g_mutex);
    Game game = g_game;
    if (g_wanted) game.pending = g_wanted->name;
    return game;
}

void Request(const std::string& name, const Lag& lag) {
    std::lock_guard lock(g_mutex);
    g_wanted = Wanted{.name = name, .lag = lag};
    if (g_game.ready) g_wanted->before = g_game.Current();
}

void Cancel() {
    std::lock_guard lock(g_mutex);
    g_wanted.reset();
}

void RenameRequest(const std::string& from, const std::string& to) {
    std::lock_guard lock(g_mutex);
    if (g_wanted && g_wanted->name == from) g_wanted->name = to;
}

}  // namespace band3::calibration
