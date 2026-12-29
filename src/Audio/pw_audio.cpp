#include "pw_audio.h"

#if BAND3_HAVE_PIPEWIRE

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/pod/builder.h>
#include <dlfcn.h>
#include <rex/logging/logger.h>
#include "master_volume.h"
#include "mic_fx.h"
#include "src/settings.h"
#include "usb_mic.h"

namespace band3::audio::pw {

namespace {

using namespace usb_mic;

// libpipewire, opened when pipewire_audio is on rather than linked, so band3
// starts where PipeWire isn't installed. The rest of the API it uses (the core,
// the registry, the SPA pods) is inline in the headers.
#define BAND3_PW_FUNCTIONS(X)                                                                \
    X(pw_init) X(pw_context_new) X(pw_context_connect) X(pw_properties_new)                  \
    X(pw_properties_set) X(pw_properties_setf) X(pw_properties_free) X(pw_stream_new)        \
    X(pw_stream_add_listener) X(pw_stream_connect) X(pw_stream_destroy)                      \
    X(pw_stream_dequeue_buffer) X(pw_stream_queue_buffer) X(pw_stream_state_as_string)       \
    X(pw_thread_loop_new) X(pw_thread_loop_get_loop) X(pw_thread_loop_start)                 \
    X(pw_thread_loop_stop) X(pw_thread_loop_lock) X(pw_thread_loop_unlock)                   \
    X(pw_thread_loop_timed_wait) X(pw_thread_loop_signal)

struct Api {
#define BAND3_PW_POINTER(name) decltype(&::name) name = nullptr;
    BAND3_PW_FUNCTIONS(BAND3_PW_POINTER)
#undef BAND3_PW_POINTER
};
Api g_api;

constexpr const char* kLibrary = "libpipewire-0.3.so.0";

// fills g_api; the library stays open for the rest of the run
bool LoadApi() {
    void* lib = dlopen(kLibrary, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char* error = dlerror();
        REXLOG_WARN("PipeWire audio: can't open {} ({}); SDL plays the sound", kLibrary,
                    error ? error : "?");
        return false;
    }
#define BAND3_PW_LOAD(name)                                                              \
    g_api.name = reinterpret_cast<decltype(g_api.name)>(dlsym(lib, #name));             \
    if (!g_api.name) {                                                                   \
        REXLOG_WARN("PipeWire audio: {} has no {}; SDL plays the sound", kLibrary, #name); \
        return false;                                                                    \
    }
    BAND3_PW_FUNCTIONS(BAND3_PW_LOAD)
#undef BAND3_PW_LOAD
    return true;
}

// the most frames a realtime callback works on at once, on the stack
constexpr size_t kBlock = 1024;

// One writer thread, one reader thread, no locks: the writer owns write_, the
// reader read_.
class Ring {
public:
    explicit Ring(size_t capacity) : buf_(capacity), mask_(capacity - 1) {}

    // reader's side
    size_t Readable() const {
        return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_relaxed);
    }
    size_t Read(float* out, size_t count) {
        const size_t r = read_.load(std::memory_order_relaxed);
        count = std::min(count, write_.load(std::memory_order_acquire) - r);
        for (size_t i = 0; i < count; i++) out[i] = buf_[(r + i) & mask_];
        read_.store(r + count, std::memory_order_release);
        return count;
    }
    void Skip(size_t count) {
        const size_t r = read_.load(std::memory_order_relaxed);
        count = std::min(count, write_.load(std::memory_order_acquire) - r);
        read_.store(r + count, std::memory_order_release);
    }

    // writer's side
    size_t Queued() const {
        return write_.load(std::memory_order_relaxed) - read_.load(std::memory_order_acquire);
    }
    size_t Write(const float* in, size_t count) {
        const size_t w = write_.load(std::memory_order_relaxed);
        count = std::min(count, buf_.size() - (w - read_.load(std::memory_order_acquire)));
        for (size_t i = 0; i < count; i++) buf_[(w + i) & mask_] = in[i];
        write_.store(w + count, std::memory_order_release);
        return count;
    }

private:
    std::vector<float> buf_;
    size_t mask_;
    std::atomic<size_t> write_{0};
    std::atomic<size_t> read_{0};
};

struct Mic {
    int slot = 0;
    pw_stream* stream = nullptr;
    spa_hook listener{};
    // the game's feed, 65536 samples (1.4 s; ReadMic keeps it under kMaxBacklog)
    Ring feed{1 << 16};
    // what the mic's thread hands the output's, after the mic effects
    Ring monitor{1 << 13};
    std::atomic<bool> monitored{false};
    std::atomic<float> gain{0.0f};
    std::atomic<float> ratio{1.0f};
    // the mic's realtime thread only
    mic_fx::Chain fx;
    float last_gain = 0.0f;
    // stats
    std::atomic<float> queued_ms{0.0f};
    std::atomic<float> queued_peak_ms{0.0f};
    std::atomic<uint64_t> drops{0};
    // what the output played of it (TakeMonitorPlayed)
    std::atomic<uint64_t> played{0};
    std::atomic<float> played_peak{0.0f};
};

struct Source {
    uint32_t id;
    std::string name;
    std::string description;
};

struct Engine {
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_registry* registry = nullptr;
    spa_hook core_listener{};
    spa_hook registry_listener{};
    int sync_seq = 0;
    bool synced = false;
    // Audio/Source nodes, under the loop's lock
    std::vector<Source> sources;

    pw_stream* output = nullptr;
    spa_hook output_listener{};
    int frames = 256;

    // the game's mix (OpenGameOutput), which only the output's realtime thread
    // calls, while fill_open
    GameFill fill;
    std::atomic<bool> fill_open{false};
    std::atomic<bool> filling{false};
    // the output stopped by itself (GameOutputLost)
    std::atomic<bool> output_lost{false};
    // PipeWire closed the connection; band3 doesn't make another
    bool core_lost = false;

    std::array<Mic, kSlots> mics;
};

Engine* g_engine = nullptr;

// audio_mute, kept by a watch (Start): the realtime threads look no setting up
std::atomic<bool> g_muted{false};

float MsFor(size_t samples) { return static_cast<float>(samples) * 1000.0f / kSampleRate; }

// --- the output: the game's sound plus the monitored mics ---

void OnOutputProcess(void* data) {
    auto& e = *static_cast<Engine*>(data);
    pw_buffer* b = g_api.pw_stream_dequeue_buffer(e.output);
    if (!b) return;
    spa_data& d = b->buffer->datas[0];
    auto* dst = static_cast<float*>(d.data);
    if (!dst) {
        g_api.pw_stream_queue_buffer(e.output, b);
        return;
    }
    constexpr uint32_t kStride = 2 * sizeof(float);
    uint32_t n = d.maxsize / kStride;
    if (b->requested) n = static_cast<uint32_t>(std::min<uint64_t>(b->requested, n));
    std::fill(dst, dst + n * 2, 0.0f);

    // the game's mix, made here as it's needed: the SDK takes a frame from what
    // the game has queued and lets it render the next. Its locks are held for
    // a copy at most (the SDK's audio_system.cpp).
    e.filling.store(true);
    if (e.fill_open.load()) e.fill(std::span<float>(dst, n * 2));
    e.filling.store(false);

    float tmp[kBlock * 2];
    const float left = kMonitorGainLeft, right = kMonitorGainRight;
    for (Mic& m : e.mics) {
        if (!m.monitored.load(std::memory_order_acquire)) continue;
        // more than a buffer and a half waiting: the mic's clock has run ahead;
        // drop the excess rather than play it late
        const size_t queued = m.monitor.Readable();
        const size_t keep = n + static_cast<size_t>(e.frames) / 2;
        if (queued > n + keep) {
            m.monitor.Skip(queued - keep);
            m.drops.fetch_add(1, std::memory_order_relaxed);
        }
        uint32_t done = 0;
        float peak = 0.0f;
        while (done < n) {
            const size_t got = m.monitor.Read(tmp, std::min<size_t>(n - done, kBlock * 2));
            for (size_t i = 0; i < got; i++) {
                dst[(done + i) * 2] += tmp[i] * left;
                dst[(done + i) * 2 + 1] += tmp[i] * right;
                peak = std::max(peak, std::fabs(tmp[i]));
            }
            done += static_cast<uint32_t>(got);
            if (got == 0) break;
        }
        m.played.fetch_add(done, std::memory_order_relaxed);
        if (peak > m.played_peak.load(std::memory_order_relaxed)) {
            m.played_peak.store(peak, std::memory_order_relaxed);
        }
    }

    if (g_muted.load(std::memory_order_relaxed)) std::fill(dst, dst + n * 2, 0.0f);
    d.chunk->offset = 0;
    d.chunk->stride = kStride;
    d.chunk->size = n * kStride;
    g_api.pw_stream_queue_buffer(e.output, b);
}

// --- a mic: the game's feed, and its monitoring ---

void OnMicProcess(void* data) {
    auto& m = *static_cast<Mic*>(data);
    pw_buffer* b = g_api.pw_stream_dequeue_buffer(m.stream);
    if (!b) return;
    const spa_data& d = b->buffer->datas[0];
    const auto* src = static_cast<const float*>(d.data);
    if (!src || !d.chunk) {
        g_api.pw_stream_queue_buffer(m.stream, b);
        return;
    }
    src = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(src) +
                                         std::min(d.chunk->offset, d.maxsize));
    const size_t n = std::min(d.chunk->size, d.maxsize - std::min(d.chunk->offset, d.maxsize)) /
                     sizeof(float);
    m.feed.Write(src, n);

    const float gain = m.monitored.load(std::memory_order_acquire)
                           ? m.gain.load(std::memory_order_relaxed)
                           : 0.0f;
    if (gain > 0.0f) {
        // the game starts playing the mic back: its effects start fresh
        if (m.last_gain <= 0.0f) m.fx.Reset();
        const float ratio = m.ratio.load(std::memory_order_relaxed);
        const float master = MasterGain();
        float tmp[kBlock];
        for (size_t done = 0; done < n;) {
            const size_t count = std::min(n - done, kBlock);
            // the game's mic gain, clipped as the game's 16-bit feed is
            for (size_t i = 0; i < count; i++) {
                tmp[i] = std::clamp(src[done + i] * ratio, -1.0f, 32767.0f / 32768.0f);
            }
            m.fx.Process(std::span(tmp, count), gain);
            for (size_t i = 0; i < count; i++) {
                tmp[i] *= master;
                if (master > 1.0f) tmp[i] = SoftLimit(tmp[i]);
            }
            const float queued = MsFor(m.monitor.Queued());
            m.queued_ms.store(queued, std::memory_order_relaxed);
            if (queued > m.queued_peak_ms.load(std::memory_order_relaxed)) {
                m.queued_peak_ms.store(queued, std::memory_order_relaxed);
            }
            m.monitor.Write(tmp, count);
            done += count;
        }
    }
    m.last_gain = gain;
    g_api.pw_stream_queue_buffer(m.stream, b);
}

void OnStreamState(void* data, pw_stream_state old, pw_stream_state state, const char* error) {
    (void)old;
    const char* what = static_cast<const char*>(data);
    if (state == PW_STREAM_STATE_ERROR) {
        REXLOG_WARN("PipeWire audio: {} failed ({})", what, error ? error : "?");
    } else {
        REXLOG_DEBUG("PipeWire audio: {} is {}", what, g_api.pw_stream_state_as_string(state));
    }
}

void OnOutputState(void* data, pw_stream_state old, pw_stream_state state, const char* error) {
    OnStreamState(const_cast<char*>("the output"), old, state, error);
    if (state == PW_STREAM_STATE_ERROR ||
        (state == PW_STREAM_STATE_UNCONNECTED && old != PW_STREAM_STATE_UNCONNECTED)) {
        static_cast<Engine*>(data)->output_lost.store(true);
    }
}

const pw_stream_events kOutputEvents = {
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = OnOutputState,
    .process = OnOutputProcess,
};

const char* const kMicNames[kSlots] = {"mic slot 1", "mic slot 2", "mic slot 3", "mic slot 4"};

void OnMicState(void* data, pw_stream_state old, pw_stream_state state, const char* error) {
    OnStreamState(const_cast<char*>(kMicNames[static_cast<Mic*>(data)->slot]), old, state, error);
}

const pw_stream_events kMicEvents = {
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = OnMicState,
    .process = OnMicProcess,
};

// --- the registry: the sources, to find a mic by its description ---

void OnGlobal(void* data, uint32_t id, uint32_t, const char* type, uint32_t,
              const spa_dict* props) {
    auto& e = *static_cast<Engine*>(data);
    if (!props || std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0) return;
    const char* cls = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    if (!cls || std::strcmp(cls, "Audio/Source") != 0) return;
    const char* name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    const char* desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
    e.sources.push_back({id, name ? name : "", desc ? desc : ""});
}

void OnGlobalRemove(void* data, uint32_t id) {
    auto& e = *static_cast<Engine*>(data);
    std::erase_if(e.sources, [id](const Source& s) { return s.id == id; });
}

const pw_registry_events kRegistryEvents = {
    .version = PW_VERSION_REGISTRY_EVENTS,
    .global = OnGlobal,
    .global_remove = OnGlobalRemove,
};

void OnCoreDone(void* data, uint32_t id, int seq) {
    auto& e = *static_cast<Engine*>(data);
    if (id == PW_ID_CORE && seq == e.sync_seq) {
        e.synced = true;
        g_api.pw_thread_loop_signal(e.loop, false);
    }
}

void OnCoreError(void* data, uint32_t id, int, int res, const char* message) {
    if (id != PW_ID_CORE || res != -EPIPE) return;
    auto& e = *static_cast<Engine*>(data);
    if (e.core_lost) return;
    e.core_lost = true;
    e.output_lost.store(true);
    REXLOG_WARN("PipeWire audio: PipeWire closed the connection ({}); there's no sound until band3 "
                "starts again", message ? message : "?");
}

const pw_core_events kCoreEvents = {
    .version = PW_VERSION_CORE_EVENTS,
    .done = OnCoreDone,
    .error = OnCoreError,
};

// the node to record for `description`: SDL names a device by its description.
// With several (the device and WirePlumber's split-PCM loopback of it,
// alsa_loopback_device.*), the device itself: the loopback's link from the mic
// is passive, and on 2026-11-12 a replug left it unlinked ("link failed: item
// deactivated before format was set") until band3 restarted. On SteamOS 2026-11
// WirePlumber hides the bare alsa_input.* node from clients, though, so there
// band3 gets the loopback.
std::string FindSource(const Engine& e, const std::string& description) {
    std::string found;
    for (const Source& s : e.sources) {
        if (s.description != description) continue;
        if (found.empty() || s.name.starts_with("alsa_input.")) found = s.name;
    }
    return found;
}

const spa_pod* AudioFormat(spa_pod_builder& builder, uint32_t channels) {
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = kSampleRate;
    info.channels = channels;
    if (channels == 1) {
        info.position[0] = SPA_AUDIO_CHANNEL_MONO;
    } else {
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
    }
    return spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
}

// the properties every band3 stream shares: one group, so one driver and one
// clock, at pipewire_audio_frames
pw_properties* StreamProps(const Engine& e, const char* category) {
    pw_properties* props =
        g_api.pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, category,
                          PW_KEY_MEDIA_ROLE, "Game", PW_KEY_APP_NAME, "band3", PW_KEY_NODE_NAME,
                          "band3", PW_KEY_NODE_DESCRIPTION, "band3", PW_KEY_NODE_GROUP,
                          "band3-audio", nullptr);
    g_api.pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%d/%d", e.frames, kSampleRate);
    g_api.pw_properties_setf(props, PW_KEY_NODE_RATE, "1/%d", kSampleRate);
    return props;
}

// under the loop's lock
bool OpenOutputLocked(Engine& e) {
    if (e.core_lost) return false;
    if (e.output && !e.output_lost.load()) return true;
    if (e.output) {
        // it failed: a new one
        g_api.pw_stream_destroy(e.output);
        e.output = nullptr;
    }
    e.output_lost.store(false);
    pw_properties* props = StreamProps(e, "Playback");
    g_api.pw_properties_set(props, PW_KEY_NODE_ALWAYS_PROCESS, "true");
    e.output = g_api.pw_stream_new(e.core, "band3", props);
    if (!e.output) return false;
    g_api.pw_stream_add_listener(e.output, &e.output_listener, &kOutputEvents, &e);
    uint8_t pod[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof pod);
    const spa_pod* params[] = {AudioFormat(builder, 2)};
    const auto flags = static_cast<pw_stream_flags>(
        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS);
    if (g_api.pw_stream_connect(e.output, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, params, 1) < 0) {
        g_api.pw_stream_destroy(e.output);
        e.output = nullptr;
        return false;
    }
    return true;
}

struct LoopLock {
    explicit LoopLock(pw_thread_loop* loop) : loop_(loop) { g_api.pw_thread_loop_lock(loop_); }
    ~LoopLock() { g_api.pw_thread_loop_unlock(loop_); }
    pw_thread_loop* loop_;
};

}

bool Start() {
    if (g_engine) return true;
    if (!REXCVAR_GET(pipewire_audio)) return false;
    if (!LoadApi()) return false;
    g_api.pw_init(nullptr, nullptr);
    auto e = std::make_unique<Engine>();
    e->frames = std::clamp(REXCVAR_GET(pipewire_audio_frames), 32, 4096);
    for (int i = 0; i < kSlots; i++) e->mics[i].slot = i;

    e->loop = g_api.pw_thread_loop_new("band3-pw", nullptr);
    if (!e->loop) {
        REXLOG_WARN("PipeWire audio: no thread loop; SDL plays the sound");
        return false;
    }
    e->context = g_api.pw_context_new(g_api.pw_thread_loop_get_loop(e->loop), nullptr, 0);
    if (!e->context) {
        REXLOG_WARN("PipeWire audio: no context; SDL plays the sound");
        return false;
    }
    if (g_api.pw_thread_loop_start(e->loop) < 0) return false;
    {
        LoopLock lock(e->loop);
        e->core = g_api.pw_context_connect(e->context, nullptr, 0);
        if (e->core) {
            pw_core_add_listener(e->core, &e->core_listener, &kCoreEvents, e.get());
            e->registry = pw_core_get_registry(e->core, PW_VERSION_REGISTRY, 0);
            pw_registry_add_listener(e->registry, &e->registry_listener, &kRegistryEvents,
                                     e.get());
            // the sources, before the mics are looked for
            e->sync_seq = pw_core_sync(e->core, PW_ID_CORE, 0);
            while (!e->synced) {
                if (g_api.pw_thread_loop_timed_wait(e->loop, 2) != 0) break;
            }
        }
    }
    if (!e->core || !e->synced) {
        REXLOG_WARN("PipeWire audio: PipeWire isn't answering ({}); SDL plays the sound",
                    e->core ? "no reply" : std::strerror(errno));
        // the loop's thread may still call into the engine: stop it, and keep
        // the engine rather than free it under that thread
        g_api.pw_thread_loop_stop(e->loop);
        e.release();
        return false;
    }
    REXLOG_INFO("PipeWire audio: band3 plays and records through PipeWire, {} frames ({:.1f} ms)",
                e->frames, e->frames * 1000.0 / kSampleRate);
    auto muted = [] { g_muted.store(rex::cvar::Query<bool>("audio_mute")); };
    rex::cvar::RegisterChangeCallback("audio_mute",
                                      [muted](std::string_view, std::string_view) { muted(); });
    muted();
    g_engine = e.release();
    return true;
}

void Stop() {
    if (!g_engine) return;
    CloseGameOutput();
    Engine& e = *g_engine;
    {
        LoopLock lock(e.loop);
        // pw_stream_destroy waits out the realtime thread
        for (Mic& m : e.mics) {
            if (m.stream) g_api.pw_stream_destroy(m.stream);
            m.stream = nullptr;
        }
        if (e.output) g_api.pw_stream_destroy(e.output);
        e.output = nullptr;
    }
    g_api.pw_thread_loop_stop(e.loop);
    // (the engine is left, as the process ends: the core and the registry still point at it)
    g_engine = nullptr;
}

bool Running() { return g_engine != nullptr; }

bool OpenGameOutput(GameFill fill) {
    if (!g_engine) return false;
    Engine& e = *g_engine;
    CloseGameOutput();
    LoopLock lock(e.loop);
    if (!OpenOutputLocked(e)) return false;
    e.fill = std::move(fill);
    e.fill_open.store(true);
    return true;
}

void CloseGameOutput() {
    if (!g_engine) return;
    Engine& e = *g_engine;
    // the output itself stays: the monitored mics play through it. Either the
    // callback sees the fill closed, or this sees the callback in it
    e.fill_open.store(false);
    while (e.filling.load()) std::this_thread::sleep_for(std::chrono::microseconds(200));
    e.fill = nullptr;
}

bool GameOutputLost() { return g_engine && g_engine->output_lost.load(); }

bool OpenMic(int slot, const std::string& description) {
    if (!g_engine || slot < 0 || slot >= kSlots) return false;
    Engine& e = *g_engine;
    LoopLock lock(e.loop);
    Mic& m = e.mics[slot];
    if (m.stream) return true;
    // the output joins the group too, so the mic and the speakers share a clock
    // from the start
    if (!OpenOutputLocked(e)) return false;
    pw_properties* props = StreamProps(e, "Capture");
    if (!description.empty()) {
        const std::string target = FindSource(e, description);
        if (target.empty()) {
            REXLOG_WARN("PipeWire audio: no source named {}", description);
            g_api.pw_properties_free(props);
            return false;
        }
        g_api.pw_properties_set(props, PW_KEY_TARGET_OBJECT, target.c_str());
        REXLOG_INFO("PipeWire audio: mic slot {} records {}", slot + 1, target);
    }
    m.stream = g_api.pw_stream_new(e.core, "band3", props);
    if (!m.stream) return false;
    g_api.pw_stream_add_listener(m.stream, &m.listener, &kMicEvents, &m);
    uint8_t pod[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof pod);
    const spa_pod* params[] = {AudioFormat(builder, 1)};
    const auto flags = static_cast<pw_stream_flags>(
        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS);
    if (g_api.pw_stream_connect(m.stream, PW_DIRECTION_INPUT, PW_ID_ANY, flags, params, 1) < 0) {
        g_api.pw_stream_destroy(m.stream);
        m.stream = nullptr;
        return false;
    }
    return true;
}

void CloseMic(int slot) {
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    Engine& e = *g_engine;
    LoopLock lock(e.loop);
    Mic& m = e.mics[slot];
    if (!m.stream) return;
    // pw_stream_destroy waits out the realtime thread
    g_api.pw_stream_destroy(m.stream);
    m.stream = nullptr;
}

size_t ReadMic(int slot, std::span<uint8_t> out) {
    if (!g_engine || slot < 0 || slot >= kSlots) return 0;
    Ring& feed = g_engine->mics[slot].feed;
    // audio the game hasn't taken for a while is dropped rather than played late
    constexpr size_t kMaxBacklogSamples = kMaxBacklogBytes / 2;
    const size_t queued = feed.Readable();
    if (queued > kMaxBacklogSamples) feed.Skip(queued - kMaxChunk / 2);
    float samples[kMaxChunk / 2];
    const size_t got = feed.Read(samples, std::min(out.size() / 2, std::size(samples)));
    for (size_t i = 0; i < got; i++) {
        const long v = std::clamp(std::lround(samples[i] * 32768.0f), -32768L, 32767L);
        const auto bits = static_cast<uint16_t>(static_cast<int16_t>(v));
        out[i * 2] = static_cast<uint8_t>(bits >> 8);
        out[i * 2 + 1] = static_cast<uint8_t>(bits);
    }
    return got * 2;
}

void SetMonitored(int slot, bool on) {
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    g_engine->mics[slot].monitored.store(on, std::memory_order_release);
}

void SetMonitorGain(int slot, float gain) {
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    g_engine->mics[slot].gain.store(gain, std::memory_order_relaxed);
}

void SetMicRatio(int slot, float ratio) {
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    g_engine->mics[slot].ratio.store(ratio, std::memory_order_relaxed);
}

MonitorStats GetMonitorStats(int slot) {
    MonitorStats stats;
    if (!g_engine || slot < 0 || slot >= kSlots) return stats;
    const Mic& m = g_engine->mics[slot];
    stats.queued_ms = m.queued_ms.load(std::memory_order_relaxed);
    stats.queued_peak_ms = m.queued_peak_ms.load(std::memory_order_relaxed);
    stats.drops = m.drops.load(std::memory_order_relaxed);
    return stats;
}

void ResetMonitorPeak(int slot) {
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    g_engine->mics[slot].queued_peak_ms.store(0.0f, std::memory_order_relaxed);
}

void TakeMonitorPlayed(int slot, uint64_t& samples, float& peak) {
    samples = 0;
    peak = 0.0f;
    if (!g_engine || slot < 0 || slot >= kSlots) return;
    Mic& m = g_engine->mics[slot];
    samples = m.played.exchange(0, std::memory_order_relaxed);
    peak = m.played_peak.exchange(0.0f, std::memory_order_relaxed);
}

}

#else

namespace band3::audio::pw {

bool Start() { return false; }
void Stop() {}
bool Running() { return false; }
bool OpenGameOutput(GameFill) { return false; }
void CloseGameOutput() {}
bool GameOutputLost() { return false; }
bool OpenMic(int, const std::string&) { return false; }
void CloseMic(int) {}
size_t ReadMic(int, std::span<uint8_t>) { return 0; }
void SetMonitored(int, bool) {}
void SetMonitorGain(int, float) {}
void SetMicRatio(int, float) {}
MonitorStats GetMonitorStats(int) { return {}; }
void ResetMonitorPeak(int) {}
void TakeMonitorPlayed(int, uint64_t& samples, float& peak) {
    samples = 0;
    peak = 0.0f;
}

}

#endif
