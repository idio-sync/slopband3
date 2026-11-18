// rexglue 0.11 port stub, removed by milestone C (band3's GPU as a v0.11 Xenos
// graphics driver): what the rest of band3 calls in Render/sync_gpu/*,
// native_view.cpp and scene_capture.cpp, which BAND3_PORT_STUBS leaves out
// (see README.md). There's no native renderer: nothing is captured or drawn.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>

#include "src/Render/native_view.h"
#include "src/Render/scene_capture.h"
#include "src/Render/target_premake.h"
#include "src/Render/sync_gpu/sync_graphics_system.h"
#include "src/Render/sync_gpu/sync_monitor.h"

#include <string>
#include <vector>

namespace band3::render {

namespace {
// what rb3e_events tells the native view, kept so its readers still see it
std::atomic<bool> g_in_song{false};
std::atomic<bool> g_song_screen{false};
}  // namespace

bool InSong() { return g_in_song.load(std::memory_order_relaxed); }
void SetInSong(bool in_song) { g_in_song.store(in_song, std::memory_order_relaxed); }
void SetScreenForVr(const char* name) {
    g_song_screen.store(name && std::string_view(name).find("game_screen") != std::string_view::npos,
                        std::memory_order_relaxed);
}
bool SongScreen() { return g_song_screen.load(std::memory_order_relaxed); }

void StopLiveView() {}
bool LiveViewOn() { return false; }
LiveViewStats GetLiveViewStats() { return {}; }
bool NativePresenting() { return false; }

PassRecordingStats GetPassRecordingStats() { return {}; }
bool RtFallbackGuest() { return false; }
std::shared_ptr<const FrameCapture> CaptureHeldFrame(const std::function<void()>&,
                                                     std::chrono::milliseconds,
                                                     std::chrono::milliseconds, bool*) {
    return nullptr;
}
void TakeAnnouncedTargets(AnnounceQueue&) {}
void TakeAnnouncedTextures(TextureAnnounceQueue&) {}

// what the harness asks the native renderer: nothing drawn, nothing counted
bool NativePresentDrawSize(uint32_t&, uint32_t&) { return false; }
bool NativePresentSizeForTest(uint32_t, uint32_t) { return false; }
void ScaleForPicture(RasterOptions&) {}
void StartLiveView(uint32_t, uint32_t, bool) {}
PresentPaintStats GetPresentPaintStats(bool) { return {}; }
std::string NativePresentedPicture(std::vector<uint32_t>&, uint32_t&, uint32_t&,
                                   std::chrono::milliseconds) {
    return "the native renderer isn't on rexglue 0.11 yet";
}
CaptureProfile GetCaptureProfile() { return {}; }
CaptureProfile CaptureProfileSince(const CaptureProfile& now, const CaptureProfile&) { return now; }
std::vector<std::chrono::steady_clock::time_point> GamePresentTimes(std::chrono::steady_clock::time_point) {
    return {};
}
uint64_t GamePresentCount() { return 0; }
// the native view's (Milestone C)
double RecentPaintLatencyMs() { return 0.0; }

MeshOwnerScope::MeshOwnerScope(uint8_t, uint32_t) {}
MeshOwnerScope::~MeshOwnerScope() {}

bool BuildTargetCapture(uint32_t, FrameCapture&, uint32_t&) { return false; }

namespace sync_gpu {

Band3GraphicsSystem* Active() { return nullptr; }

void Band3GraphicsSystem::SetVblankFreeRunning(bool) {}
SyncGpuStats Band3GraphicsSystem::Stats() const { return {}; }

std::string Pm4OpcodeName(uint32_t opcode) { return std::to_string(opcode); }
const char* WaitBandName(int) { return "?"; }
SyncCpDelta DeltaOf(const SyncCpStats&, const SyncCpStats&) { return {}; }

}  // namespace sync_gpu
}  // namespace band3::render
