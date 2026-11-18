#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <format>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <unordered_set>
#include "generated/band3_init.h"
#include "src/Audio/mic_health.h"
#include "src/Audio/usb_mic.h"

// Logs whether the game still hears the USB mics band3 feeds (see
// Audio/mic_health.h), from the game's side of the mic:
//
//  - Singer::Poll reads its singer's GameMic only while the MicXbox under it is
//    running (rb3-xenon Singer.cpp; checked against 0x826F7798), so each song's
//    singer polls are counted against the GameMic::Update calls they make.
//  - GameMic::Update leaves the pitch detector's energy and pitch in the GameMic.
//  - The MicXbox's running flag, gains, volume and mute are read wherever the
//    game passes through here, and a change is logged as it's seen.
//  - MicXbox::Start/Stop, ProfileMgr::ForceMicGain and the vocal player's
//    enabled state and pauses are logged as they happen, Start/Stop with the
//    guest return addresses that led to them.
//
// Every 10 s of singing, and at each pause, one line sums it up next to what
// band3 fed; a warning says when band3 fed a voice that the game didn't hear.

extern "C" void __imp__Singer__Poll_826F7798(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GameMic__Update(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MicXbox__Start(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MicXbox__Stop(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ProfileMgr__ForceMicGain(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ProfileMgr__UpdateMicLevels(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__VocalPlayer__LocalSetEnabledState(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__VocalPlayer__SetPaused(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MicClientMapper__SetNumberOfPlayers(PPCContext& ctx, uint8_t* base);

namespace {

using namespace band3::audio;
using namespace band3::audio::usb_mic;
using Clock = std::chrono::steady_clock;

// Mic (the base class): the pitch detector's gain, ProfileMgr::UpdateMicLevels'
// fourth ratio_sliders value (stfs f0,8(r31))
constexpr uint32_t kMic_DetectorGain = 0x8;
// MicXbox, from its accessors: IsRunning (lbz 13), SetMute (0x9068), GetGain
// (0x9070), GetOutputGain (0x9074), GetSensitivity (0x9078); the volume as a
// ratio is the one Hooks/usb_mic.cpp reads (0x9064)
constexpr uint32_t kMicXbox_Running = 0xD;
constexpr uint32_t kMicXbox_Volume = 0x9064;
constexpr uint32_t kMicXbox_Mute = 0x9068;
constexpr uint32_t kMicXbox_Gain = 0x9070;
constexpr uint32_t kMicXbox_OutputGain = 0x9074;
constexpr uint32_t kMicXbox_Sensitivity = 0x9078;
// GameMic, from GameMic::Update (lwz r4,0(r31); stfs to 40 and 44) and
// GameMicManager::GetEnergyForMic (lfs f1,40)
constexpr uint32_t kGameMic_MicID = 0x0;
constexpr uint32_t kGameMic_LastEnergy = 0x28;
constexpr uint32_t kGameMic_LastPitch = 0x2C;

constexpr auto kReportEvery = std::chrono::seconds(10);
// what band3 fed counts as someone singing: a loud enough peak, and enough
// level on average that it isn't one knock
constexpr double kVoicePeakDb = -30.0;
constexpr double kVoiceRmsDb = -50.0;

float LoadFloat(uint8_t* base, uint32_t addr) {
    return std::bit_cast<float>(static_cast<uint32_t>(REX_LOAD_U32(addr)));
}

struct MicState {
    bool running = false;
    bool muted = false;
    float volume = 0.0f;
    float gain = 0.0f;
    float output_gain = 0.0f;
    float sensitivity = 0.0f;
    float detector_gain = 0.0f;

    bool operator==(const MicState&) const = default;
};

MicState ReadMicState(uint8_t* base, uint32_t mic) {
    MicState s;
    s.running = REX_LOAD_U8(mic + kMicXbox_Running) != 0;
    s.muted = REX_LOAD_U8(mic + kMicXbox_Mute) != 0;
    s.volume = LoadFloat(base, mic + kMicXbox_Volume);
    s.gain = LoadFloat(base, mic + kMicXbox_Gain);
    s.output_gain = LoadFloat(base, mic + kMicXbox_OutputGain);
    s.sensitivity = LoadFloat(base, mic + kMicXbox_Sensitivity);
    s.detector_gain = LoadFloat(base, mic + kMic_DetectorGain);
    return s;
}

std::string Describe(const MicState& s) {
    return std::format("{}, gain {:.2f}, sensitivity {:.2f}, detector gain {:.2f}, volume {:.2f}{}, "
                       "output gain {:.2f}",
                       s.running ? "running" : "NOT running", s.gain, s.sensitivity,
                       s.detector_gain, s.volume, s.muted ? " (muted)" : "", s.output_gain);
}

double Db(double ratio) { return ratio > 0.0 ? 20.0 * std::log10(ratio) : -120.0; }

// band3's side, from the mic threads
struct Fed {
    std::atomic<uint64_t> samples{0};
    std::atomic<double> sum_squares{0.0};
    std::atomic<uint32_t> peak{0};
};
std::array<Fed, kSlots> g_fed;

// the game's side, under g_mutex
std::mutex g_mutex;
Clock::time_point g_window_start{};
Clock::time_point g_last_poll{};
uint64_t g_singer_polls = 0;
uint64_t g_mic_reads = 0;
uint64_t g_pitch_frames = 0;
double g_energy_sum = 0.0;
float g_energy_max = 0.0f;
int32_t g_last_mic_id = -1;
std::unordered_set<uint32_t> g_game_mics_seen;
std::array<uint32_t, kSlots> g_known_mic{};
std::array<MicState, kSlots> g_known_state{};
// GameMic::Update calls made from inside Singer::Poll, on its thread
thread_local bool t_in_singer_poll = false;

int SlotOf(uint32_t mic) {
    if (!mic) return -1;
    for (int i = 0; i < kSlots; i++) {
        if (UsbMicGameMic(i) == mic) return i;
    }
    return -1;
}

// Logs any change to a fed MicXbox's state since it was last looked at.
// Caller holds g_mutex.
void CheckMicStates(uint8_t* base, const char* where) {
    for (int i = 0; i < kSlots; i++) {
        const uint32_t mic = UsbMicGameMic(i);
        if (!mic) continue;
        const MicState now = ReadMicState(base, mic);
        if (g_known_mic[i] != mic) {
            REXLOG_INFO("Mic health: mic slot {} feeds the game's MicXbox {:08X}: {} ({})", i + 1,
                        mic, Describe(now), where);
        } else if (!(g_known_state[i] == now)) {
            REXLOG_INFO("Mic health: mic slot {}'s game mic changed ({}): {} -> {}", i + 1, where,
                        Describe(g_known_state[i]), Describe(now));
        }
        g_known_mic[i] = mic;
        g_known_state[i] = now;
    }
}

// the guest return addresses: the caller's, and the two above it as each saved
// its link register at -8 from its caller's stack pointer (the back chain)
std::string Callers(const PPCContext& ctx, uint8_t* base) {
    std::string text = std::format("{:08X}", static_cast<uint32_t>(ctx.lr));
    uint32_t sp = ctx.r1.u32;
    for (int depth = 0; depth < 2; depth++) {
        const uint32_t back = REX_LOAD_U32(sp);
        // a sane back chain only goes up the stack, and not far
        if (back <= sp || back - sp > 0x10000) break;
        const uint32_t lr = REX_LOAD_U32(back - 8);
        if (lr < 0x82000000 || lr >= 0x84000000) break;
        text += std::format(" < {:08X}", lr);
        sp = back;
    }
    return text;
}

// Starts a new window, forgetting what was counted. Caller holds g_mutex.
void ResetWindow() {
    for (auto& fed : g_fed) {
        fed.samples = 0;
        fed.sum_squares = 0.0;
        fed.peak = 0;
    }
    g_window_start = Clock::now();
    g_singer_polls = g_mic_reads = g_pitch_frames = 0;
    g_energy_sum = 0.0;
    g_energy_max = 0.0f;
}

// Logs the window so far and starts a new one. Caller holds g_mutex.
void Report(uint8_t* base, const char* why) {
    const auto now = Clock::now();
    const double seconds = std::chrono::duration<double>(now - g_window_start).count();
    if (g_singer_polls > 0) {
        std::string fed_text;
        bool fed_voice = false;
        for (int i = 0; i < kSlots; i++) {
            const uint64_t samples = g_fed[i].samples.exchange(0);
            const double sum = g_fed[i].sum_squares.exchange(0.0);
            const uint32_t peak = g_fed[i].peak.exchange(0);
            if (!samples) continue;
            const double rms_db = Db(std::sqrt(sum / static_cast<double>(samples)));
            const double peak_db = Db(peak / 32768.0);
            if (rms_db >= kVoiceRmsDb && peak_db >= kVoicePeakDb) fed_voice = true;
            fed_text += std::format("; band3 fed mic slot {} {:.1f} s at {:.0f} dBFS RMS, peak {:.0f}",
                                    i + 1, samples / static_cast<double>(kSampleRate), rms_db,
                                    peak_db);
        }
        if (fed_text.empty()) fed_text = "; band3 fed no mic";
        const double energy_avg = g_mic_reads ? g_energy_sum / g_mic_reads : 0.0;
        REXLOG_INFO("Mic health: {:.0f} s {}: singers polled {} times, read their mic {} (mic ID "
                    "{}), energy avg {:.3f} max {:.3f}, a pitch in {} frames{}",
                    seconds, why, g_singer_polls, g_mic_reads, g_last_mic_id, energy_avg,
                    g_energy_max, g_pitch_frames, fed_text);
        if (fed_voice && (g_mic_reads == 0 || g_energy_max <= 0.0f || g_pitch_frames == 0)) {
            std::string state;
            for (int i = 0; i < kSlots; i++) {
                if (g_known_mic[i]) {
                    state += std::format("; mic slot {}: {}", i + 1, Describe(g_known_state[i]));
                }
            }
            REXLOG_WARN("Mic health: band3 fed a voice the game didn't hear ({}){}",
                        g_mic_reads == 0 ? "its singers never read their mic"
                                         : "its pitch detector heard nothing",
                        state);
        }
    }
    ResetWindow();
}

const char* StateName(uint32_t state) {
    switch (state) {
    case 0: return "enabled";
    case 1: return "disabled";
    case 2: return "being saved";
    case 3: return "dropping in";
    case 4: return "disconnected";
    default: return "unknown";
    }
}

}

void band3::audio::NoteMicHealthFed(int slot, std::span<const uint8_t> pcm) {
    if (slot < 0 || slot >= kSlots) return;
    double sum = 0.0;
    uint32_t peak = 0;
    const size_t count = pcm.size() / 2;
    for (size_t i = 0; i < count; i++) {
        const auto sample = static_cast<int16_t>(pcm[i * 2] << 8 | pcm[i * 2 + 1]);
        const double x = sample / 32768.0;
        sum += x * x;
        const auto magnitude = static_cast<uint32_t>(sample < 0 ? -int32_t{sample} : sample);
        if (magnitude > peak) peak = magnitude;
    }
    Fed& fed = g_fed[slot];
    fed.samples += count;
    fed.sum_squares += sum;
    uint32_t seen = fed.peak.load(std::memory_order_relaxed);
    while (peak > seen && !fed.peak.compare_exchange_weak(seen, peak)) {
    }
}

// Singer::Poll(this, ms, pos, min pitch, max pitch), each song frame per singer
extern "C" REX_FUNC(Singer__Poll_826F7798)
{
    t_in_singer_poll = true;
    __imp__Singer__Poll_826F7798(ctx, base);
    t_in_singer_poll = false;

    std::lock_guard<std::mutex> lock(g_mutex);
    const auto now = Clock::now();
    // a new song, or the first: what was counted before it is stale
    if (now - g_last_poll > std::chrono::seconds(2)) ResetWindow();
    g_last_poll = now;
    g_singer_polls++;
    CheckMicStates(base, "during a song");
    if (now - g_window_start >= kReportEvery) Report(base, "of singing");
}

// GameMic::Update(this), which runs the pitch detector over the mic's audio
extern "C" REX_FUNC(GameMic__Update)
{
    const uint32_t game_mic = ctx.r3.u32;
    __imp__GameMic__Update(ctx, base);
    if (!t_in_singer_poll) return;

    const float energy = LoadFloat(base, game_mic + kGameMic_LastEnergy);
    const float pitch = LoadFloat(base, game_mic + kGameMic_LastPitch);
    const auto mic_id = static_cast<int32_t>(REX_LOAD_U32(game_mic + kGameMic_MicID));
    std::lock_guard<std::mutex> lock(g_mutex);
    g_mic_reads++;
    g_energy_sum += energy;
    if (energy > g_energy_max) g_energy_max = energy;
    if (pitch > 0.0f) g_pitch_frames++;
    g_last_mic_id = mic_id;
    if (g_game_mics_seen.insert(game_mic).second) {
        REXLOG_INFO("Mic health: a singer reads the GameMic at {:08X} (mic ID {})", game_mic,
                    mic_id);
    }
}

// MicXbox::Start(this): Singer::Poll only reads a running mic
extern "C" REX_FUNC(MicXbox__Start)
{
    const uint32_t mic = ctx.r3.u32;
    const bool was_running = REX_LOAD_U8(mic + kMicXbox_Running) != 0;
    const std::string callers = Callers(ctx, base);
    __imp__MicXbox__Start(ctx, base);
    const int slot = SlotOf(mic);
    if (slot < 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    REXLOG_INFO("Mic health: mic slot {}'s game mic started{} (called from {})", slot + 1,
                was_running ? ", already running" : "", callers);
    CheckMicStates(base, "MicXbox::Start");
}

// MicXbox::Stop(this)
extern "C" REX_FUNC(MicXbox__Stop)
{
    const uint32_t mic = ctx.r3.u32;
    const bool was_running = REX_LOAD_U8(mic + kMicXbox_Running) != 0;
    const std::string callers = Callers(ctx, base);
    __imp__MicXbox__Stop(ctx, base);
    const int slot = SlotOf(mic);
    if (slot < 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    REXLOG_INFO("Mic health: mic slot {}'s game mic stopped{} (called from {})", slot + 1,
                was_running ? "" : ", already stopped", callers);
    CheckMicStates(base, "MicXbox::Stop");
}

// ProfileMgr::ForceMicGain(this, singer, gain): a forced gain outlasts a
// replugged mic, since UpdateMicLevels prefers it to the profile's
extern "C" REX_FUNC(ProfileMgr__ForceMicGain)
{
    const auto singer = static_cast<int32_t>(ctx.r4.u32);
    const double gain = ctx.f1.f64;
    const std::string callers = Callers(ctx, base);
    __imp__ProfileMgr__ForceMicGain(ctx, base);
    std::lock_guard<std::mutex> lock(g_mutex);
    REXLOG_INFO("Mic health: the game forces singer {}'s mic gain to {:.2f}{} (called from {})",
                singer + 1, gain, gain < 0.0 ? " (no longer forced)" : "", callers);
    CheckMicStates(base, "ProfileMgr::ForceMicGain");
}

// ProfileMgr::UpdateMicLevels(this, singer): the gains a mic gets
extern "C" REX_FUNC(ProfileMgr__UpdateMicLevels)
{
    __imp__ProfileMgr__UpdateMicLevels(ctx, base);
    std::lock_guard<std::mutex> lock(g_mutex);
    CheckMicStates(base, "ProfileMgr::UpdateMicLevels");
}

// VocalPlayer::LocalSetEnabledState(this, state, ...)
extern "C" REX_FUNC(VocalPlayer__LocalSetEnabledState)
{
    const uint32_t state = ctx.r4.u32;
    __imp__VocalPlayer__LocalSetEnabledState(ctx, base);
    std::lock_guard<std::mutex> lock(g_mutex);
    REXLOG_INFO("Mic health: the vocal player is {}", StateName(state));
    CheckMicStates(base, "the vocal player's state");
}

// VocalPlayer::SetPaused(this, paused), at every pause, a dropped controller's
// included
extern "C" REX_FUNC(VocalPlayer__SetPaused)
{
    const bool paused = ctx.r4.u8 != 0;
    __imp__VocalPlayer__SetPaused(ctx, base);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (paused) Report(base, "until a pause");
    REXLOG_INFO("Mic health: the vocal player {}", paused ? "paused" : "resumed");
    CheckMicStates(base, paused ? "pausing" : "resuming");
    // the audio fed while paused isn't the game's to hear
    if (!paused) ResetWindow();
}

// MicClientMapper::SetNumberOfPlayers(this, count): a new count unlocks every
// mic and maps them again
extern "C" REX_FUNC(MicClientMapper__SetNumberOfPlayers)
{
    const auto count = static_cast<int32_t>(ctx.r4.u32);
    __imp__MicClientMapper__SetNumberOfPlayers(ctx, base);
    REXLOG_INFO("Mic health: the game sets its local singers to {}", count);
}
