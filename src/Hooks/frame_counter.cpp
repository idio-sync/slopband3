#include <rex/platform/perf.h>
#include <rex/ppc/hook.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <bit>
#include <cstdint>
#include "generated/band3_init.h"
#include "src/Hooks/auto_singer.h"
#include "src/Hooks/autoplay.h"
#include "src/Hooks/band_size.h"
#include "src/Hooks/calibration.h"
#include "src/Hooks/char_physics_hooks.h"
#include "src/Hooks/frame_steps.h"
#include "src/Hooks/head_to_head.h"
#include "src/Hooks/keyboard_search.h"
#include "src/Hooks/music_video.h"
#include "src/Hooks/mouse_hover.h"
#include "src/Hooks/quit_button.h"
#include "src/Hooks/vr_view.h"
#include "src/Net/home_assistant.h"
#include "src/Net/http_server.h"
#include "src/Party/party_band.h"
#include "src/Test/game_state.h"
#include "src/Test/test_server.h"

// Counts the frames RB3 draws, for the test harness's `wait frames=N`, keeps
// the song's position for the web server's /status and Home Assistant, runs the game work the
// web server's requests wait on (src/Net/http_server.h), and sends the game
// the keys typed into Deluxe's search (keyboard_search.h), hovers the
// mouse over the focused list's rows (mouse_hover.h), and tells Discord's Ask
// to Join how many are in the band (band_size.h), writes Head to Head's
// readouts by the highways (head_to_head.h), applies the harness's
// per-player autoplay mid-song (autoplay.h), and has the main menu follow
// party mode's settings as they change (quit_button.h), reads the calibration
// and sets a preset picked in the pause menu (calibration.h), and counts the
// unpaused frames character physics steps by (char_physics_hooks.h) and the
// 60 Hz ones the once-a-frame effects do (frame_steps.h).
// App::DrawRegular runs once per frame; profiling builds also give it its zone
// here, next to the others in profile_zones.cpp.

namespace {

// The song's clock: TaskMgr::Seconds(TaskMgr*, TimeReference) reads its
// timeline's seconds (one reference less a few milliseconds of latency). There's
// no timeline while the song loads, and it's below zero before the song starts.
constexpr uint32_t kTheTaskMgr = 0x82E051A0;     // TaskMgr object
constexpr uint32_t kTaskMgr_Timeline = 40;       // its timeline*
constexpr uint32_t kTimeline_Seconds = 16;       // float

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

float LoadFloat(uint8_t* base, uint32_t addr) {
    return std::bit_cast<float>(Load32(base, addr));
}

void RecordSongTime(uint8_t* base) {
    auto& state = band3::test::GameState::Get();
    if (!state.InGame()) return;
    const uint32_t timeline = Load32(base, kTheTaskMgr + kTaskMgr_Timeline);
    if (!timeline) return;
    const float seconds = LoadFloat(base, timeline + kTimeline_Seconds);
    state.SetSongTime(seconds >= 0.0f ? static_cast<int32_t>(seconds * 1000.0f) : -1);
}

}

extern "C" void __imp__App__DrawRegular(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(App__DrawRegular)
{
#ifdef REXGLUE_ENABLE_PROFILING
    REX_PROFILE_SCOPE("RB3 App::DrawRegular");
#endif
    band3::test::GameState::Get().CountFrame();
    band3::char_physics::CountFrame(base);
    band3::frame_steps::RunFrame();
    if (band3::test::Enabled() || band3::http::Enabled() || band3::ha::Configured()) {
        RecordSongTime(base);
    }
    band3::http::RunGameJobs(ctx, base);
    band3::keyboard_search::RunFrame(ctx, base);
    band3::mouse_hover::RunFrame(ctx, base);
    band3::music_video::RunFrame(base);
    band3::vr_view::RunFrame(ctx, base);
    band3::band_size::RunFrame(ctx, base);
    band3::head_to_head::RunFrame(ctx, base);
    band3::party_queue::RunBandFrame(ctx, base);
    band3::auto_singer::RunFrame(ctx, base);
    band3::autoplay::RunFrame(ctx, base);
    band3::quit_button::RunFrame(ctx, base);
    band3::calibration::RunFrame(ctx, base);
    __imp__App__DrawRegular(ctx, base);
}
