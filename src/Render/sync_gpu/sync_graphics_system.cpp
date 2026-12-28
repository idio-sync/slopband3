#include "src/Render/sync_gpu/sync_graphics_system.h"

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
// pthread_getcpuclockid
#include <pthread.h>
#include <time.h>
#define BAND3_THREAD_CPU_CLOCK 1
#endif
#ifndef BAND3_THREAD_CPU_CLOCK
#define BAND3_THREAD_CPU_CLOCK 0
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "src/Hooks/frame_pacing.h"
#include "src/Launcher/launcher_platform.h"
#include "src/Render/query_answers.h"
#include "src/Render/sync_gpu/sync_monitor.h"
#include "src/settings.h"

// See sync_graphics_system.h.

namespace band3::render::sync_gpu {

namespace {

std::atomic<Band3GraphicsSystem*> g_active{nullptr};

// For unknown-register counts; without the file all count as known.
#if __has_include(<rex/xenos/register_table.inc>)
#define BAND3_HAVE_REGISTER_TABLE 1
constexpr uint32_t kKnownRegisters[] = {
#define REXGPU_REGISTER(index, type, name) index,
#include <rex/xenos/register_table.inc>
#undef REXGPU_REGISTER
};
#else
#define BAND3_HAVE_REGISTER_TABLE 0
#endif

// as Xenia's WorkerThreadMain
constexpr auto kIdleWait = std::chrono::milliseconds(100);
// vblank thread: refresh-rate reread, watchdog and summary intervals
constexpr int64_t kModeReadNs = 1'000'000'000;
constexpr int64_t kWatchNs = 1'000'000'000;
constexpr int64_t kSummaryNs = 10'000'000'000;

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// As Xenia's Memory::TranslatePhysical: low 29 bits, null past 512 MB, here
// through v0.11's IPhysicalMemory
struct PhysicalMemory final : GuestMemory {
    rex::IPhysicalMemory* memory = nullptr;

    uint8_t* TranslatePhysical(uint32_t address, uint32_t size) override {
        if (!memory) return nullptr;
        const uint32_t physical = address & 0x1FFFFFFF;
        if (uint64_t(physical) + size > 0x20000000) return nullptr;
        auto span = memory->GetWritablePhysicalSpan(rex::PhysicalRange{physical, size ? size : 1});
        return span ? reinterpret_cast<uint8_t*>(span->data()) : nullptr;
    }
};

}  // namespace

struct Band3GraphicsSystem::Impl {
    PhysicalMemory memory;
    SyncCommandProcessor cp;

    // the title's, from AttachTitle until Detach
    rex::IGuestInterrupts* interrupts = nullptr;
    // its refresh rate (TitleInfo's video mode), in place of VdQueryVideoMode
    std::atomic<double> refresh_hz{60.0};
    std::atomic<bool> running{false};
    // cap_free_running || native_vblank_free_running, set under
    // free_running_mutex so concurrent changes can't leave it stale
    std::atomic<bool> free_running{false};
    std::atomic<bool> cap_free_running{false};
    std::mutex free_running_mutex;
    std::atomic<uint64_t> vblanks{0};
    std::atomic<bool> warned_no_thread{false};

    std::mutex wake_mutex;
    std::condition_variable wake_cv;
    bool wake = false;

    // the threads' guards: destroyed to stop and join them
    rex::ScopeGuard cp_thread;
    rex::ScopeGuard vblank_thread;
    // set by the thread as it starts: a handle (Windows) or CPU clock (Linux)
    struct ThreadClock {
        std::atomic<void*> handle{nullptr};
#if BAND3_THREAD_CPU_CLOCK
        clockid_t clock{};
        // clock is set before this, and never after
        std::atomic<bool> has_clock{false};
#endif
    };
    ThreadClock cp_clock;
    ThreadClock vblank_clock;

    Impl() : cp(memory, MakeHooks(), MakeConfig()) {
        cp.SetQueryLog(REXCVAR_GET(native_query_log));
    }

    ~Impl() {
#ifdef _WIN32
        for (ThreadClock* c : {&cp_clock, &vblank_clock})
            if (void* h = c->handle.exchange(nullptr)) CloseHandle(static_cast<HANDLE>(h));
#endif
    }

    SyncCpHooks MakeHooks() {
        SyncCpHooks hooks;
        hooks.interrupt = [this](uint32_t source, uint32_t cpu) { DispatchInterrupt(source, cpu); };
        hooks.write_pointer_updated = [this] { Wake(); };
        // pacing::SleepFor, not sleep_for: on Windows that can take a whole
        // 15.6 ms timer tick and stall every frame behind the vsync wait.
        // Short waits yield as in Xenia unless native_sync_short_wait_us.
        hooks.wait = [](uint32_t wait) {
            if (wait >= 0x100) {
                pacing::SleepFor(int64_t(wait / 0x100) * 1'000'000);
            } else if (const int32_t us = REXCVAR_GET(native_sync_short_wait_us); us > 0) {
                pacing::SleepFor(int64_t(us) * 1'000);
            } else {
                std::this_thread::yield();
            }
        };
        // all but the first swap and query log lines are unexpected
        hooks.log = [](const std::string& line) {
            if (line.find("first XE_SWAP") != std::string::npos ||
                line.starts_with("sync gpu: query log:"))
                REXLOG_INFO("{}", line);
            else
                REXLOG_WARN("{}", line);
        };
        return hooks;
    }

    static SyncCpConfig MakeConfig() {
        SyncCpConfig config;
        config.fake_sample_count = SyncCpSampleCount(REXCVAR_GET(native_query_sample_count));
        return config;
    }

    static std::string FreeRunningWhy() {
        return REXCVAR_GET(native_vblank_free_running)
                   ? "(native_vblank_free_running)"
                   : "while the frame cap paces the game";
    }

    void ApplyFreeRunning() {
        std::lock_guard lock(free_running_mutex);
        const bool free = REXCVAR_GET(native_vblank_free_running) || cap_free_running.load();
        if (free_running.exchange(free) != free)
            REXLOG_INFO("sync gpu: vblank {}", free ? "free-running (1 ms) " + FreeRunningWhy()
                                                    : std::string("at the guest's refresh rate"));
    }

    void Wake() {
        {
            std::lock_guard lock(wake_mutex);
            wake = true;
        }
        wake_cv.notify_one();
    }

    // the title's interrupt callback (VdSetGraphicsInterruptCallback), on this
    // host thread as hardware thread `cpu`
    void DispatchInterrupt(uint32_t source, uint32_t cpu) {
        if (!interrupts) return;
        if (!interrupts->RaiseGraphicsInterrupt(source, cpu) && !warned_no_thread.exchange(true))
            REXLOG_ERROR("sync gpu: an interrupt off the GPU's own threads, not raised");
    }

    // Xenia's CommandProcessor::WorkerThreadMain, without its spin
    int CpMain() {
        CaptureCurrentThread(cp_clock);
        while (running.load(std::memory_order_acquire)) {
            if (cp.ExecutePending()) continue;
            std::unique_lock lock(wake_mutex);
            wake_cv.wait_for(lock, kIdleWait,
                             [this] { return wake || !running.load(std::memory_order_acquire); });
            wake = false;
        }
        return 0;
    }

    // Xenia's vsync worker and MarkVblank on a fixed beat (FrameCapSchedule)
    // instead of its 1 ms poll; plus the watchdog and summary
    int VblankMain() {
        CaptureCurrentThread(vblank_clock);
        pacing::FrameCapSchedule schedule;
        StallWatch watch;
        double hz = 60;
        int64_t next_mode = 0;
        int64_t next_watch = NowNs() + kWatchNs;
        int64_t summary_start = NowNs();
        int64_t next_summary = summary_start + kSummaryNs;
        SyncCpStats summary_from = cp.stats();
        uint64_t vblanks_from = 0;
        while (running.load(std::memory_order_acquire)) {
            int64_t now = NowNs();
            if (now >= next_mode) {
                const double guest = refresh_hz.load(std::memory_order_relaxed);
                if (guest != hz && next_mode)
                    REXLOG_INFO("sync gpu: vblank at {:.5g} Hz (was {:.5g})", guest, hz);
                else if (!next_mode)
                    REXLOG_INFO("sync gpu: vblank at {:.5g} Hz{}", guest,
                                free_running.load() ? ", free-running (1 ms) " + FreeRunningWhy()
                                                    : std::string());
                hz = guest;
                next_mode = now + kModeReadNs;
            }
            const bool free = free_running.load(std::memory_order_relaxed);
            schedule.SetPeriod(VblankPeriodNs(hz, free));
            const int64_t go = schedule.Next(now);
            if (go > now) {
                // only a pacing vblank needs WaitUntil's precision
                if (free)
                    pacing::SleepFor(go - now);
                else
                    pacing::WaitUntil(go);
            }
            if (!running.load(std::memory_order_acquire)) break;
            cp.IncrementCounter();
            vblanks.fetch_add(1, std::memory_order_relaxed);
            DispatchInterrupt(0, 2);

            now = NowNs();
            if (now >= next_watch) {
                for (const std::string& line : watch.Check(cp.current_wait(), cp.read_index(),
                                                           cp.write_index()))
                    REXLOG_WARN("{}", line);
                next_watch = now + kWatchNs;
            }
            if (now >= next_summary) {
                const SyncCpStats stats = cp.stats();
                const uint64_t v = vblanks.load(std::memory_order_relaxed);
                REXLOG_INFO("{}", SummaryLine(DeltaOf(stats, summary_from),
                                              double(now - summary_start) / 1e9, v - vblanks_from));
                summary_from = stats;
                vblanks_from = v;
                summary_start = now;
                next_summary = now + kSummaryNs;
            }
        }
        return 0;
    }

    static void CaptureCurrentThread(ThreadClock& clock) {
#ifdef _WIN32
        HANDLE self = nullptr;
        if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self,
                            THREAD_QUERY_LIMITED_INFORMATION, FALSE, 0))
            clock.handle.store(self);
#elif BAND3_THREAD_CPU_CLOCK
        if (pthread_getcpuclockid(pthread_self(), &clock.clock) == 0)
            clock.has_clock.store(true, std::memory_order_release);
#else
        (void)clock;
#endif
    }

    // kernel + user; -1 if unknown
    static double ThreadMs(const ThreadClock& clock) {
#ifdef _WIN32
        HANDLE h = static_cast<HANDLE>(clock.handle.load());
        FILETIME created, exited, kernel, user;
        if (!h || !GetThreadTimes(h, &created, &exited, &kernel, &user)) return -1;
        auto ticks = [](const FILETIME& f) {
            return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime;
        };
        // 100 ns ticks
        return double(ticks(kernel) + ticks(user)) / 1e4;
#elif BAND3_THREAD_CPU_CLOCK
        // a thread that has exited reads as an error
        timespec t{};
        if (!clock.has_clock.load(std::memory_order_acquire) ||
            clock_gettime(clock.clock, &t) != 0)
            return -1;
        return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
#else
        (void)clock;
        return -1;
#endif
    }

    // a host thread that may raise interrupts; false on failure
    bool StartThread(const char* name, rex::ScopeGuard& guard, std::function<int()> body) {
        auto started = interrupts->StartHostThread(name, [body = std::move(body)](std::stop_token) { body(); });
        if (!started) {
            REXLOG_ERROR("sync gpu: couldn't start the {} thread", name);
            return false;
        }
        guard = std::move(*started);
        return true;
    }
};

Band3GraphicsSystem::Band3GraphicsSystem() : impl_(std::make_unique<Impl>()) {
    rex::cvar::RegisterChangeCallback("native_query_sample_count",
                                      [this](std::string_view, std::string_view) {
                                          impl_->cp.SetFakeSampleCount(SyncCpSampleCount(
                                              REXCVAR_GET(native_query_sample_count)));
                                      });
    rex::cvar::RegisterChangeCallback("native_query_log", [this](std::string_view,
                                                                 std::string_view) {
        impl_->cp.SetQueryLog(REXCVAR_GET(native_query_log));
    });
    impl_->ApplyFreeRunning();
    rex::cvar::RegisterChangeCallback("native_vblank_free_running",
                                      [this](std::string_view, std::string_view) {
                                          impl_->ApplyFreeRunning();
                                      });
}

Band3GraphicsSystem::~Band3GraphicsSystem() {
    Detach();
    rex::cvar::UnregisterChangeCallbacks("native_query_sample_count");
    rex::cvar::UnregisterChangeCallbacks("native_query_log");
    rex::cvar::UnregisterChangeCallbacks("native_vblank_free_running");
}

// Direct3D 12 (v011/present_d3d12.h) or SDL_gpu's Vulkan (present_sdl.h);
// SDL_gpu's Metal has no shaders from band3
bool CanPresentNativeOnly() {
#if defined(_WIN32) || defined(__linux__)
    return true;
#else
    return false;
#endif
}

rex::Result<void> Band3GraphicsSystem::Attach(const rex::TitleInfo& info, rex::IPhysicalMemory& memory,
                                              rex::IGuestInterrupts& interrupts) {
    Impl& s = *impl_;
    if (s.running.load()) return rex::Ok();
    s.memory.memory = &memory;
    s.interrupts = &interrupts;
    s.refresh_hz.store(info.video_mode.refresh_rate > 0 ? double(info.video_mode.refresh_rate) : 60.0);
#if BAND3_HAVE_REGISTER_TABLE
    s.cp.SetKnownRegisters(kKnownRegisters);
    REXLOG_INFO("sync gpu: {} known registers (register_table.inc)", std::size(kKnownRegisters));
#endif
    // a frame cap that started before this attached (StartFrameCap runs in
    // OnInit, the title's GPU at launch) paces the game: the vblank runs free
    s.cap_free_running.store(pacing::CapOn());
    s.ApplyFreeRunning();
    s.running.store(true, std::memory_order_release);
    if (!s.StartThread("band3 GPU sync", s.cp_thread, [&s] { return s.CpMain(); }) ||
        !s.StartThread("band3 GPU vblank", s.vblank_thread, [&s] { return s.VblankMain(); })) {
        Detach();
        return rex::Err(rex::ErrorCategory::kNotFound, "the GPU's threads didn't start");
    }
    g_active.store(this, std::memory_order_release);
    if (QueryAnswersOn())
        REXLOG_INFO("sync gpu: command processor and vblank threads started (queries answered "
                    "with the pixels their draws cover)");
    else
        REXLOG_INFO("sync gpu: command processor and vblank threads started (queries answered "
                    "with {} samples)",
                    REXCVAR_GET(native_query_sample_count));
    return rex::Ok();
}

uint32_t Band3GraphicsSystem::ReadRegister(uint32_t index) { return impl_->cp.MmioRead(index * 4); }

void Band3GraphicsSystem::WriteRegister(uint32_t index, uint32_t value) {
    impl_->cp.MmioWrite(index * 4, value);
}

void Band3GraphicsSystem::InitializeRingBuffer(uint32_t ptr, uint32_t size_log2) {
    impl_->cp.InitializeRingBuffer(ptr, size_log2);
    REXLOG_INFO("sync gpu: ring at {:08X}, {} bytes", ptr, impl_->cp.primary_buffer_size());
}

void Band3GraphicsSystem::EnableReadPointerWriteBack(uint32_t ptr, uint32_t block_size_log2) {
    impl_->cp.EnableReadPointerWriteBack(ptr, block_size_log2);
    REXLOG_INFO("sync gpu: read pointer write-back at {:08X} (block 2^{})", ptr, block_size_log2);
}

void Band3GraphicsSystem::Detach() {
    Impl& s = *impl_;
    Band3GraphicsSystem* self = this;
    g_active.compare_exchange_strong(self, nullptr, std::memory_order_acq_rel);
    if (!s.running.exchange(false)) return;
    s.cp.RequestStop();
    s.Wake();
    // the guards stop and join the threads
    s.cp_thread.Reset();
    s.vblank_thread.Reset();
    s.interrupts = nullptr;
    REXLOG_INFO("sync gpu: stopped");
}

void Band3GraphicsSystem::SetVblankFreeRunning(bool free_running) {
    impl_->cap_free_running.store(free_running);
    impl_->ApplyFreeRunning();
}

GammaRamp Band3GraphicsSystem::DisplayGamma() const { return impl_->cp.DisplayGamma(); }

SyncGpuStats Band3GraphicsSystem::Stats() const {
    SyncGpuStats s;
    s.cp = impl_->cp.stats();
    s.vblanks = impl_->vblanks.load(std::memory_order_relaxed);
    s.thread_ms = Impl::ThreadMs(impl_->cp_clock);
    s.vblank_thread_ms = Impl::ThreadMs(impl_->vblank_clock);
    return s;
}

Band3GraphicsSystem* Active() { return g_active.load(std::memory_order_acquire); }

}  // namespace band3::render::sync_gpu
