#include "usb_mic_capture.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_thread.h>
#include <rex/audio/flags.h>
#include <rex/logging.h>
#include "master_volume.h"
#include "mic_fx.h"
#include "pw_audio.h"
#include "src/settings.h"
#include "usb_mic.h"

namespace band3::audio {

namespace {

using namespace usb_mic;

// how often to look for microphones, and notice them going away
constexpr std::chrono::milliseconds kScanInterval{2000};

// what the game takes: MicXbox::GetSampleRate, mono, the console's byte order
constexpr SDL_AudioSpec kGameSpec{SDL_AUDIO_S16BE, 1, kSampleRate};
// what band3 plays a mic to the speakers as, after the game's mic effects
constexpr SDL_AudioSpec kMonitorSpec{SDL_AUDIO_F32, 2, kSampleRate};

// SDL's PipeWire backend runs each device's stream on a thread of its own at
// normal priority, so on a busy Steam Deck it misses PipeWire's deadline now
// and then; with the short buffers monitoring asks for (10.7 ms) a missed
// deadline is a dropped buffer, a click in the song. The first callback
// on each of those threads raises it as SDL raises its own audio threads
// (a nice level through RealtimeKit, not realtime). The playback thread also
// plays the game's sound, which shares the device.
template <SDL_ThreadPriority kPriority>
void SDLCALL RaiseAudioThread(void*, SDL_AudioStream*, int, int) {
    thread_local bool raised = false;
    if (raised) return;
    raised = true;
    if (!SDL_SetCurrentThreadPriority(kPriority)) {
        REXLOG_WARN("USB mics: couldn't raise SDL's audio thread ({})", SDL_GetError());
    }
}

struct Device {
    SDL_AudioDeviceID id;
    std::string name;
};

struct MicSlot {
    int index = 0;
    // part of a device name to record, from usb_mic_devices
    std::string wanted;
    // with usb_mic_devices empty, slot 1 records the default device, which SDL
    // keeps following when the default changes
    bool use_default = false;
    SDL_AudioStream* stream = nullptr;
    // pipewire_audio: PipeWire records it instead (pw_audio.h)
    bool pw = false;
    SDL_AudioDeviceID device = 0;
    std::string name;
    // logged that it isn't there or won't open, so each scan doesn't repeat it
    bool reported_missing = false;
    // usb_mic_monitor: the slot played to the speakers, the game's volume for
    // it (0 while the game doesn't play it back), and its mic effects
    SDL_AudioStream* monitor = nullptr;
    // pipewire_audio: PipeWire's realtime thread plays it instead
    bool pw_monitor = false;
    float monitor_gain = 0.0f;
    mic_fx::Chain monitor_fx;
    // the audio waiting to be played ahead of each new chunk, in ms: the last,
    // the most since the game started playing the mic back, and the backlogs
    // dropped (MonitorFallenBehind)
    float monitor_queued_ms = 0.0f;
    float monitor_queued_peak_ms = 0.0f;
    uint64_t monitor_drops = 0;
};

// something records the slot, SDL or PipeWire
bool Recording(const MicSlot& s) { return s.stream != nullptr || s.pw; }
bool Monitoring(const MicSlot& s) { return s.monitor != nullptr || s.pw_monitor; }

class Capture {
public:
    Capture() {
        for (int i = 0; i < kSlots; i++) slots_[i].index = i;
    }

    bool Start() {
        const int tone = REXCVAR_GET(usb_mic_test_tone);
        if (tone > 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            tone_.emplace(static_cast<double>(tone), Clock::now());
            tone_hz_ = tone;
            running_ = true;
            REXLOG_INFO("USB mics: singing a {} Hz test tone into mic slot 1", tone);
        }

        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            if (tone > 0) {
                // the tone needs no recording; only monitoring goes
                REXLOG_WARN("USB mics: can't play mics to the speakers ({})", SDL_GetError());
                return true;
            }
            REXLOG_WARN("USB mics: audio recording isn't available ({})", SDL_GetError());
            return false;
        }
        sdl_audio_ = true;
        if (tone > 0) {
            // the watcher only opens and closes monitoring
            watcher_ = std::thread([this] { WatchLoop(); });
            return true;
        }

        auto names = ParseDeviceList(REXCVAR_GET(usb_mic_devices));
        if (names.size() > static_cast<size_t>(kSingers)) {
            REXLOG_WARN("USB mics: the game has {} singers; ignoring microphones after the {}rd",
                        kSingers, kSingers);
            names.resize(kSingers);
        }
        if (names.empty()) {
            slots_[0].use_default = true;
        } else {
            for (size_t i = 0; i < names.size(); i++) slots_[i].wanted = names[i];
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_ = true;
        }
        watcher_ = std::thread([this] { WatchLoop(); });
        return true;
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(stop_mutex_);
            stop_ = true;
        }
        stop_cv_.notify_all();
        if (watcher_.joinable()) watcher_.join();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_ = false;
            tone_.reset();
            for (auto& slot : slots_) {
                Close(slot);
                CloseMonitor(slot);
            }
        }
        if (sdl_audio_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sdl_audio_ = false;
    }

    bool Running() {
        std::lock_guard<std::mutex> lock(mutex_);
        return running_;
    }

    // closes what records `slot` and opens it again (see ReopenUsbMic)
    void Reopen(int slot) {
        if (slot < 0 || slot >= kSlots) return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // SDL's stream or PipeWire's (pipewire_audio)
            if (!running_ || tone_ || !Recording(slots_[slot])) return;
            Close(slots_[slot]);
        }
        Scan();
    }

    bool Ready(int slot) {
        if (slot < 0 || slot >= kSlots) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return false;
        if (tone_) return slot == 0;
        return Recording(slots_[slot]);
    }

    // the game side's progress, reported by Hooks/usb_mic.cpp
    template <typename F>
    void UpdateGameSide(int slot, F update) {
        if (slot < 0 || slot >= kSlots) return;
        std::lock_guard<std::mutex> lock(mutex_);
        update(game_side_[slot]);
    }

    UsbMicStatus Status() {
        std::lock_guard<std::mutex> lock(mutex_);
        UsbMicStatus status;
        status.running = running_;
        status.test_tone = tone_ ? tone_hz_ : 0;
        status.devices = device_names_;
        for (int i = 0; i < kSlots; i++) {
            status.slots[i] = game_side_[i];
            if (tone_) {
                if (i == 0) status.slots[i].device = "test tone";
            } else if (Recording(slots_[i])) {
                status.slots[i].device = slots_[i].name;
            }
            status.slots[i].monitored = Monitoring(slots_[i]);
            status.slots[i].monitor_gain = slots_[i].monitor_gain;
            if (slots_[i].pw_monitor) {
                const pw::MonitorStats stats = pw::GetMonitorStats(i);
                status.slots[i].monitor_queued_ms = stats.queued_ms;
                status.slots[i].monitor_queued_peak_ms = stats.queued_peak_ms;
                status.slots[i].monitor_drops = stats.drops;
            } else {
                status.slots[i].monitor_queued_ms = slots_[i].monitor_queued_ms;
                status.slots[i].monitor_queued_peak_ms = slots_[i].monitor_queued_peak_ms;
                status.slots[i].monitor_drops = slots_[i].monitor_drops;
            }
        }
        return status;
    }

    size_t Read(int slot, std::span<uint8_t> out) {
        if (slot < 0 || slot >= kSlots) return 0;
        // whole samples only
        out = out.first(out.size() & ~size_t{1});
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return 0;
        if (tone_) return slot == 0 ? tone_->Read(out, Clock::now()) : 0;

        if (slots_[slot].pw) return pw::ReadMic(slot, out);
        SDL_AudioStream* stream = slots_[slot].stream;
        if (!stream) return 0;
        DropBacklog(stream);
        const int got = SDL_GetAudioStreamData(stream, out.data(), static_cast<int>(out.size()));
        return got > 0 ? static_cast<size_t>(got) : 0;
    }

    bool Monitored(int slot) {
        if (slot < 0 || slot >= kSlots) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        return Monitoring(slots_[slot]);
    }

    bool AnyMonitored() {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::ranges::any_of(slots_, Monitoring);
    }

    void Monitor(int slot, std::span<const uint8_t> pcm) {
        if (slot < 0 || slot >= kSlots || pcm.empty()) return;
        std::lock_guard<std::mutex> lock(mutex_);
        MicSlot& s = slots_[slot];
        // nothing to hear while the game doesn't play the mic back
        if (!s.monitor || s.monitor_gain <= 0.0f) return;
        // stereo floats queued, in mono 16-bit bytes as MonitorFallenBehind counts
        const auto queued = static_cast<size_t>(SDL_GetAudioStreamQueued(s.monitor)) / 4;
        s.monitor_queued_ms = static_cast<float>(queued) * 1000.0f / (kSampleRate * 2);
        s.monitor_queued_peak_ms = std::max(s.monitor_queued_peak_ms, s.monitor_queued_ms);
        if (MonitorFallenBehind(queued)) {
            SDL_ClearAudioStream(s.monitor);
            s.monitor_drops++;
        }
        std::array<float, kMaxChunk / 2> samples;
        const size_t count = std::min(pcm.size() / 2, samples.size());
        for (size_t i = 0; i < count; i++) {
            const auto bits = static_cast<uint16_t>(pcm[i * 2] << 8 | pcm[i * 2 + 1]);
            samples[i] = static_cast<int16_t>(bits) / 32768.0f;
        }
        s.monitor_fx.Process(std::span(samples.data(), count), s.monitor_gain);
        std::array<float, kMaxChunk> stereo;
        // band3's volume, as the game's sound has it (game_volume, and Home
        // Assistant's Volume and Mute), soft-limited as the game's is when louder
        const float master = MasterGain();
        for (size_t i = 0; i < count; i++) {
            stereo[i * 2] = samples[i] * kMonitorGainLeft * master;
            stereo[i * 2 + 1] = samples[i] * kMonitorGainRight * master;
            if (master > 1.0f) {
                stereo[i * 2] = SoftLimit(stereo[i * 2]);
                stereo[i * 2 + 1] = SoftLimit(stereo[i * 2 + 1]);
            }
        }
        SDL_PutAudioStreamData(s.monitor, stereo.data(), static_cast<int>(count * 2 * sizeof(float)));
    }

    void SetMonitorGain(int slot, float gain) {
        if (slot < 0 || slot >= kSlots) return;
        std::lock_guard<std::mutex> lock(mutex_);
        MicSlot& s = slots_[slot];
        if (s.pw_monitor) {
            if (gain == s.monitor_gain) return;
            // its realtime thread resets the effects when the gain rises from 0
            if (gain > 0.0f && s.monitor_gain <= 0.0f) pw::ResetMonitorPeak(slot);
            pw::SetMonitorGain(slot, gain);
            s.monitor_gain = gain;
            return;
        }
        if (!s.monitor || gain == s.monitor_gain) return;
        if (gain <= 0.0f) {
            // what's left from before the game stopped playing the mic back
            SDL_ClearAudioStream(s.monitor);
        } else if (s.monitor_gain <= 0.0f) {
            // the game starts playing it back, its effects fresh
            s.monitor_fx.Reset();
            s.monitor_queued_peak_ms = 0.0f;
        }
        s.monitor_gain = gain;
    }

private:
    // audio the game hasn't taken for a while (a loading screen, a stall) is
    // dropped rather than played late
    static void DropBacklog(SDL_AudioStream* stream) {
        std::array<uint8_t, kMaxChunk> discard;
        int available = SDL_GetAudioStreamAvailable(stream);
        if (available <= static_cast<int>(kMaxBacklogBytes)) return;
        while (available > static_cast<int>(kMaxChunk)) {
            const int want = std::min(available - static_cast<int>(kMaxChunk),
                                      static_cast<int>(discard.size()));
            if (SDL_GetAudioStreamData(stream, discard.data(), want) <= 0) return;
            available = SDL_GetAudioStreamAvailable(stream);
        }
    }

    static void Close(MicSlot& slot) {
        if (slot.stream) SDL_DestroyAudioStream(slot.stream);
        slot.stream = nullptr;
        if (slot.pw) pw::CloseMic(slot.index);
        slot.pw = false;
        slot.device = 0;
    }

    static void CloseMonitor(MicSlot& slot) {
        if (slot.monitor) SDL_DestroyAudioStream(slot.monitor);
        slot.monitor = nullptr;
        if (slot.pw_monitor) {
            pw::SetMonitored(slot.index, false);
            pw::SetMonitorGain(slot.index, 0.0f);
        }
        slot.pw_monitor = false;
        slot.monitor_gain = 0.0f;
    }

    // Opens monitoring for every slot something feeds while usb_mic_monitor is
    // on, and closes it otherwise. All or none: the game's mics share one
    // effects chain, whose dry signal band3 turns off while it plays them
    // (Hooks/usb_mic.cpp), so a slot it couldn't play would go unheard.
    void UpdateMonitors() {
        bool wanted = REXCVAR_GET(usb_mic_monitor) && !monitor_failed_;
        if (!REXCVAR_GET(usb_mic_monitor)) monitor_failed_ = false;
        // PipeWire plays only what it records; the test tone isn't
        if (pw::Running() && tone_) wanted = false;
        for (int i = 0; i < kSlots && wanted; i++) {
            MicSlot& slot = slots_[i];
            const bool fed = tone_ ? i == 0 : Recording(slot);
            if (!fed || Monitoring(slot)) continue;
            if (slot.pw) {
                pw::SetMonitorGain(i, 0.0f);
                pw::SetMonitored(i, true);
                slot.pw_monitor = true;
                slot.monitor_gain = 0.0f;
                REXLOG_INFO("USB mics: PipeWire plays mic slot {} to the speakers", i + 1);
                continue;
            }
            slot.monitor = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                     &kMonitorSpec, nullptr, nullptr);
            if (!slot.monitor) {
                REXLOG_WARN("USB mics: can't play mic slot {} to the speakers ({}); the game "
                            "plays the mics back",
                            i + 1, SDL_GetError());
                monitor_failed_ = true;
                wanted = false;
                break;
            }
            // audio_mute silences band3's playback as it does the game's
            SDL_SetAudioStreamGain(slot.monitor, REXCVAR_GET(audio_mute) ? 0.0f : 1.0f);
            SDL_SetAudioStreamGetCallback(
                slot.monitor, RaiseAudioThread<SDL_THREAD_PRIORITY_TIME_CRITICAL>, nullptr);
            slot.monitor_gain = 0.0f;
            slot.monitor_fx.Reset();
            SDL_ResumeAudioStreamDevice(slot.monitor);
            REXLOG_INFO("USB mics: band3 plays mic slot {} to the speakers", i + 1);
        }
        for (int i = 0; i < kSlots; i++) {
            MicSlot& slot = slots_[i];
            const bool fed = tone_ ? i == 0 : Recording(slot);
            if (Monitoring(slot) && (!wanted || !fed)) {
                CloseMonitor(slot);
                REXLOG_INFO("USB mics: the game plays mic slot {} back again", i + 1);
            }
        }
    }

    void WatchLoop() {
        std::unique_lock<std::mutex> lock(stop_mutex_);
        while (!stop_) {
            lock.unlock();
            Scan();
            lock.lock();
            stop_cv_.wait_for(lock, kScanInterval, [this] { return stop_.load(); });
        }
    }

    static std::vector<Device> ListDevices() {
        std::vector<Device> devices;
        int count = 0;
        SDL_AudioDeviceID* ids = SDL_GetAudioRecordingDevices(&count);
        if (!ids) return devices;
        for (int i = 0; i < count; i++) {
            const char* name = SDL_GetAudioDeviceName(ids[i]);
            devices.push_back({ids[i], name ? name : ""});
        }
        SDL_free(ids);
        return devices;
    }

    // opens each slot's microphone when it appears, closes it when it goes
    void Scan() {
        const std::vector<Device> devices = ListDevices();
        std::lock_guard<std::mutex> lock(mutex_);
        device_names_.clear();
        for (const auto& d : devices) device_names_.push_back(d.name);
        ScanMics(devices);
        UpdateMonitors();
        LogPipeWireMonitoring();
    }

    // every 10 s (5 scans), how much PipeWire played of each monitored mic, while
    // the game plays it back
    void LogPipeWireMonitoring() {
        if (++scans_since_log_ < 5) return;
        scans_since_log_ = 0;
        for (int i = 0; i < kSlots; i++) {
            if (!slots_[i].pw_monitor) continue;
            uint64_t samples = 0;
            float peak = 0.0f;
            pw::TakeMonitorPlayed(i, samples, peak);
            // quiet while the game doesn't play the mic back (menus)
            if (samples == 0 && slots_[i].monitor_gain <= 0.0f) continue;
            REXLOG_INFO("USB mics: PipeWire played {:.1f} s of mic slot {} in 10 s, at most {:.1f} "
                        "dBFS (volume {:.2f})",
                        static_cast<double>(samples) / kSampleRate, i + 1,
                        peak > 0.0f ? 20.0 * std::log10(peak) : -144.0, slots_[i].monitor_gain);
        }
    }

    void ScanMics(const std::vector<Device>& devices) {
        if (tone_) return;
        for (int i = 0; i < kSlots; i++) {
            MicSlot& slot = slots_[i];
            if (Recording(slot)) {
                // SDL (and PipeWire) moves a default-device stream to the new default itself,
                // so it only goes when no microphone is left
                const bool present =
                    slot.use_default ? !devices.empty()
                                     : std::ranges::any_of(devices, [&](const Device& d) {
                                           return d.id == slot.device;
                                       });
                if (present) continue;
                REXLOG_INFO("USB mics: {} (mic slot {}) disconnected", slot.name, i + 1);
                Close(slot);
                continue;
            }
            if (!slot.use_default && slot.wanted.empty()) continue;

            std::optional<Device> device;
            if (slot.use_default) {
                if (devices.empty()) {
                    ReportMissing(slot, i, "a microphone");
                    continue;
                }
                device = Device{SDL_AUDIO_DEVICE_DEFAULT_RECORDING, "the default microphone"};
            } else {
                for (const auto& d : devices) {
                    if (NameMatches(d.name, slot.wanted) && !InUse(d.id)) {
                        device = d;
                        break;
                    }
                }
                if (!device) {
                    ReportMissing(slot, i, "\"" + slot.wanted + "\"");
                    continue;
                }
            }

            if (pw::Running()) {
                // SDL names a device by its PipeWire description
                if (pw::OpenMic(i, slot.use_default ? "" : device->name)) {
                    slot.pw = true;
                    slot.device = device->id;
                    slot.name = device->name;
                    slot.reported_missing = false;
                    REXLOG_INFO("USB mics: mic slot {} is {}, through PipeWire", i + 1, slot.name);
                    continue;
                }
                if (!slot.reported_missing) {
                    REXLOG_WARN("USB mics: PipeWire couldn't record {}", device->name);
                }
                slot.reported_missing = true;
                continue;
            }
            slot.stream = SDL_OpenAudioDeviceStream(device->id, &kGameSpec, nullptr, nullptr);
            if (!slot.stream) {
                if (!slot.reported_missing) {
                    REXLOG_WARN("USB mics: couldn't record {} ({})", device->name, SDL_GetError());
                }
                slot.reported_missing = true;
                continue;
            }
            SDL_SetAudioStreamPutCallback(slot.stream, RaiseAudioThread<SDL_THREAD_PRIORITY_HIGH>,
                                          nullptr);
            SDL_ResumeAudioStreamDevice(slot.stream);
            slot.device = device->id;
            slot.name = device->name;
            slot.reported_missing = false;
            REXLOG_INFO("USB mics: mic slot {} is {} (SDL device {})", i + 1, slot.name,
                        slot.device);
        }
    }

    void ReportMissing(MicSlot& slot, int index, const std::string& what) {
        if (slot.reported_missing) return;
        slot.reported_missing = true;
        REXLOG_INFO("USB mics: waiting for {} for mic slot {}", what, index + 1);
    }

    bool InUse(SDL_AudioDeviceID id) const {
        return std::ranges::any_of(slots_,
                                   [id](const MicSlot& s) { return Recording(s) && s.device == id; });
    }

    std::mutex stop_mutex_;
    std::condition_variable stop_cv_;
    std::atomic<bool> stop_{false};
    std::thread watcher_;
    bool sdl_audio_ = false;

    // shared by the watcher and the game's mic threads
    std::mutex mutex_;
    bool running_ = false;
    std::array<MicSlot, kSlots> slots_{};
    std::optional<ToneSource> tone_;
    int tone_hz_ = 0;
    std::vector<std::string> device_names_;
    // a slot's monitoring wouldn't open, so none is until usb_mic_monitor is
    // turned off and on
    bool monitor_failed_ = false;
    int scans_since_log_ = 0;
    // device stays empty here; Status fills it in
    std::array<UsbMicSlotStatus, kSlots> game_side_{};
};

// lives for the whole run: the game's mic threads may still read it while
// band3 shuts down, so stopping only closes the microphones
Capture& GetCapture() {
    static Capture* capture = new Capture();
    return *capture;
}

}

void ConfigureUsbMicAudioBuffers() {
#ifdef __linux__
    if (!REXCVAR_GET(usb_mics) || !REXCVAR_GET(usb_mic_monitor)) return;
    const std::string frames = std::to_string(kMonitorBufferFrames);
    // normal priority: the environment variable of the same name wins
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames.c_str());
    const char* used = SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
    REXLOG_INFO("USB mics: audio buffers of {} frames, for monitoring", used ? used : frames.c_str());
#endif
}

void StartUsbMics() {
    if (!REXCVAR_GET(usb_mics) || GetCapture().Running()) return;
    GetCapture().Start();
}

void StopUsbMics() {
    if (GetCapture().Running()) GetCapture().Stop();
}

bool UsbMicsRunning() { return GetCapture().Running(); }

bool UsbMicReady(int slot) { return GetCapture().Ready(slot); }

void ReopenUsbMic(int slot) { GetCapture().Reopen(slot); }

size_t ReadUsbMic(int slot, std::span<uint8_t> out) { return GetCapture().Read(slot, out); }

void NoteUsbMicThread(int slot) {
    GetCapture().UpdateGameSide(slot, [](UsbMicSlotStatus& s) { s.thread = true; });
}

void NoteUsbMicConnect(int slot, bool accepted) {
    GetCapture().UpdateGameSide(slot, [accepted](UsbMicSlotStatus& s) {
        s.connected = accepted;
        if (!accepted) s.refusals++;
    });
}

void NoteUsbMicDisconnect(int slot) {
    GetCapture().UpdateGameSide(slot, [](UsbMicSlotStatus& s) { s.connected = false; });
}

void NoteUsbMicFed(int slot, size_t bytes) {
    GetCapture().UpdateGameSide(slot, [bytes](UsbMicSlotStatus& s) { s.bytes_fed += bytes; });
}

void NoteUsbMicGain(int slot, float ratio) {
    GetCapture().UpdateGameSide(slot, [ratio](UsbMicSlotStatus& s) { s.gain = ratio; });
    // PipeWire's monitoring plays the mic at the gain the game's feed has
    pw::SetMicRatio(slot, ratio);
}

UsbMicStatus GetUsbMicStatus() { return GetCapture().Status(); }

bool UsbMicMonitored(int slot) { return GetCapture().Monitored(slot); }

bool AnyUsbMicMonitored() { return GetCapture().AnyMonitored(); }

void MonitorUsbMic(int slot, std::span<const uint8_t> pcm) { GetCapture().Monitor(slot, pcm); }

void SetUsbMicMonitorGain(int slot, float gain) { GetCapture().SetMonitorGain(slot, gain); }

}
