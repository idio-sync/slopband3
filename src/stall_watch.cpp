#include "src/stall_watch.h"

#include "src/Render/sync_gpu/native_only.h"
#include "src/proc_stats.h"
#include "src/settings.h"

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include "src/windows_context.h"
#endif

#ifdef __linux__
#include <dirent.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// See stall_watch.h.

namespace band3::stall_watch {
namespace {

using namespace std::chrono_literals;

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// the game thread's marks in its last frame (steady-clock nanoseconds), and
// its frames so far
std::atomic<int64_t> g_begin{0}, g_present{0}, g_finish{0}, g_pace{0}, g_end{0};
std::atomic<uint64_t> g_frames{0};
// the native renderer's worker: what it's doing, since when
std::atomic<int> g_worker{0};
std::atomic<int64_t> g_worker_since{0};
// the paint watchdog's: the window's last paint, whether it wants paints, and
// the thread that paints it (Linux's thread id; 0 unknown)
std::atomic<int64_t> g_paint{0};
std::atomic<bool> g_paints_wanted{false};
std::atomic<int64_t> g_wanted_since{0};  // paints wanted again from (a restore)
std::atomic<int> g_ui_tid{0};

constexpr auto kPoll = 10ms;
constexpr int64_t kSampleEveryNs = 50'000'000;
constexpr int64_t kLogEveryNs = 2'000'000'000;
constexpr int kMaxFrames = 24;   // of a stack
constexpr int kMaxSamples = 16;  // of each thread's stacks in a stall
// the paint watchdog: a gap it starts watching, the one it warns of, how
// often it says a gap goes on, and how recent a game frame must be for the
// game to count as running (a process stopped whole isn't a stopped paint)
constexpr int64_t kPaintGapWatchNs = 1'000'000'000;
constexpr int64_t kPaintGapWarnNs = 5'000'000'000;
constexpr int64_t kPaintGapRepeatNs = 60'000'000'000;
constexpr int64_t kGameRunsNs = 1'000'000'000;

const char* WorkerName(int w) {
    switch (Worker(w)) {
    case Worker::kWaiting: return "waiting";
    case Worker::kRecording: return "recording a frame";
    case Worker::kGpuWait: return "waiting for the GPU";
    case Worker::kIdle: break;
    }
    return "idle";
}

struct Stack {
    uint64_t pc[kMaxFrames];
    int n = 0;
};

// what's cheap to know about the process at a moment
struct Snapshot {
    int64_t ns = 0;
    double game_cpu_ms = -1, cp_cpu_ms = -1;
    uint64_t read_bytes = 0, write_bytes = 0, read_ops = 0, write_ops = 0, other_ops = 0;
    uint64_t page_faults = 0;
    uint64_t private_mb = 0;
    // Linux: what of the I/O reached storage, and the faults that read it
    uint64_t storage_read = 0, storage_write = 0, major_faults = 0;
    // the game thread game_cpu_ms is of (it moves at boot)
    const void* game_thread = nullptr;
    int worker = 0;
    int64_t worker_since = 0;
};

// a stall's stack samples, by thread
struct Samples {
    std::vector<Stack> game, cp, worker;
};

// a frame that ran long, as FrameEnd hands it over
struct LongFrame {
    uint64_t frame = 0;
    int64_t start = 0, begin = 0, present = 0, finish = 0, pace = 0, end = 0;
};

#ifdef _WIN32
// a thread to sample, and its stack's range (its TEB's NT_TIB)
struct Sampled {
    HANDLE handle = nullptr;
    uint64_t stack_lo = 0, stack_hi = 0;
};

// NtQueryInformationThread's ThreadBasicInformation, which has the TEB
struct BasicInfo {
    LONG exit_status;
    PVOID teb;
    HANDLE process, thread;
    ULONG_PTR affinity;
    LONG priority, base_priority;
};
using QueryThread = LONG(WINAPI*)(HANDLE, int, PVOID, ULONG, PULONG);

// the stack's range now: its base and the limit committed so far
bool StackRange(Sampled& t) {
    static const auto query = reinterpret_cast<QueryThread>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
    BasicInfo info{};
    if (!query || query(t.handle, 0, &info, sizeof(info), nullptr) != 0 || !info.teb) return false;
    const NT_TIB* tib = static_cast<const NT_TIB*>(info.teb);
    t.stack_lo = reinterpret_cast<uint64_t>(tib->StackLimit);
    t.stack_hi = reinterpret_cast<uint64_t>(tib->StackBase);
    return t.stack_lo < t.stack_hi;
}

// The suspended thread's stack from ctx, by its functions' unwind data;
// nothing here allocates (the thread may hold the heap's lock), and a frame
// without unwind data (a leaf: on x86-64 its return address is on top) is read
// only inside the stack's range.
void Unwind(const Sampled& t, CONTEXT& ctx, Stack& s) {
    DWORD64& pc = windows_context::Pc(ctx);
    DWORD64& sp = windows_context::Sp(ctx);
    while (s.n < kMaxFrames) {
        s.pc[s.n++] = pc;
        DWORD64 image = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image, nullptr);
        if (fn) {
            PVOID handler_data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, pc, fn, &ctx, &handler_data,
                             &establisher, nullptr);
        } else {
            if (windows_context::kLeafReadsStack && (sp < t.stack_lo || sp + 8 > t.stack_hi))
                break;
            windows_context::StepOutOfLeaf(ctx);
        }
        if (!pc || sp < t.stack_lo || sp >= t.stack_hi) break;
    }
}

// Unwind, but a fault in it only cuts the stack short: a thread caught in a
// prologue or in code whose unwind data is off has RtlVirtualUnwind read
// through a register that isn't a frame (a read of -1 ended a heap-tracking
// soak, 2026-10-28), and the watcher must never be what takes the game down.
void UnwindGuarded(const Sampled& t, CONTEXT& ctx, Stack& s) {
    __try {
        Unwind(t, ctx, s);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                  : EXCEPTION_CONTINUE_SEARCH) {
    }
}

// The thread's stack, sampled while it's suspended.
Stack SampleStack(Sampled& t) {
    Stack s;
    if (!t.handle || !StackRange(t)) return s;
    if (SuspendThread(t.handle) == DWORD(-1)) return s;
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(t.handle, &ctx)) UnwindGuarded(t, ctx, s);
    ResumeThread(t.handle);
    return s;
}

double CpuMs(HANDLE thread) {
    FILETIME created, exited, kernel, user;
    if (!thread || !GetThreadTimes(thread, &created, &exited, &kernel, &user)) return -1;
    auto ticks = [](const FILETIME& f) {
        return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    };
    return double(ticks(kernel) + ticks(user)) / 1e4;
}

// the emulated GPU's command processor thread, by the name the SDK gives it
// (as test_server.cpp's CpThreadMs finds it), or with renderer native the
// sync-only GPU's (sync_graphics_system.h); or null
HANDLE OpenCpThread() {
    const wchar_t* const cp_name =
        band3::render::sync_gpu::NativeOnly() ? L"band3 GPU sync" : L"GPU Commands";
    using GetDescription = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    const auto get_description = reinterpret_cast<GetDescription>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));
    HANDLE snap =
        get_description ? CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0) : INVALID_HANDLE_VALUE;
    if (snap == INVALID_HANDLE_VALUE) return nullptr;
    HANDLE found = nullptr;
    const DWORD pid = GetCurrentProcessId();
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    for (BOOL ok = Thread32First(snap, &te); ok && !found; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SUSPEND_RESUME |
                                  THREAD_GET_CONTEXT,
                              FALSE, te.th32ThreadID);
        if (!h) continue;
        PWSTR name = nullptr;
        if (SUCCEEDED(get_description(h, &name)) && name) {
            if (std::wcsstr(name, cp_name)) found = h;
            LocalFree(name);
        }
        if (found != h) CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

// module+RVA, as crash_trace.cpp writes its frames
std::string Frame(uint64_t pc) {
    HMODULE mod = nullptr;
    char name[MAX_PATH] = "?";
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(pc), &mod);
    if (mod) GetModuleFileNameA(mod, name, MAX_PATH);
    const char* base = std::strrchr(name, '\\');
    char out[MAX_PATH + 32];
    std::snprintf(out, sizeof(out), "%s+0x%llX", base ? base + 1 : name,
                  static_cast<unsigned long long>(pc - reinterpret_cast<uint64_t>(mod)));
    return out;
}
#endif

#ifdef __linux__
// a /proc file's text (they're small; 64 KB at most), or empty
std::string ReadSmall(const char* path) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    std::string out;
    char buf[4096];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0 && out.size() < 64 * 1024)
        out.append(buf, size_t(n));
    close(fd);
    return out;
}

std::string TaskFile(int tid, const char* name) {
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d/%s", tid, name);
    return ReadSmall(path);
}

int Tid() { return int(syscall(SYS_gettid)); }

// the thread's time on a CPU, or -1
double TaskCpuMs(int tid) {
    if (tid <= 0) return -1;
    const int64_t ns = proc_stats::SchedstatRunNs(TaskFile(tid, "schedstat"));
    return ns < 0 ? -1 : double(ns) / 1e6;
}

// the thread of the process whose name starts with `name`, or 0. Linux keeps
// 15 characters of a name, so a longer one ("band3 GPU sync thread") is cut
// to "band3 GPU sync " and only its start matches.
int FindTask(std::string_view name) {
    name = name.substr(0, 15);
    DIR* dir = opendir("/proc/self/task");
    if (!dir) return 0;
    int found = 0;
    while (dirent* e = readdir(dir)) {
        const int tid = std::atoi(e->d_name);
        if (tid > 0 &&
            proc_stats::CommName(TaskFile(tid, "comm")).substr(0, name.size()) == name) {
            found = tid;
            break;
        }
    }
    closedir(dir);
    return found;
}

// x86-64's numbers for the system calls a thread that paints may wait in
const char* SyscallName(int64_t n) {
#ifdef __x86_64__
    switch (n) {
    case 0: return "read";
    case 1: return "write";
    case 7: return "poll";
    case 16: return "ioctl";
    case 23: return "select";
    case 35: return "nanosleep";
    case 202: return "futex";
    case 230: return "clock_nanosleep";
    case 232: return "epoll_wait";
    case 270: return "pselect6";
    case 271: return "ppoll";
    case 281: return "epoll_pwait";
    case 441: return "epoll_pwait2";
    default: break;
    }
#else
    (void)n;
#endif
    return nullptr;
}
#endif

// a thread's CPU time for a log: "12.3 ms", or "unknown"
[[maybe_unused]] std::string CpuText(double ms) {
    if (ms < 0) return "unknown";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f ms", ms);
    return buf;
}

class Watcher {
 public:
    static Watcher& Get() {
        // never destroyed: an exit that skips Stop mustn't destroy a running
        // thread
        static Watcher* w = new Watcher;
        return *w;
    }

    void EnsureStarted() {
        if (started_.load(std::memory_order_relaxed)) return;
        std::lock_guard lock(mutex_);
        if (started_.load() || stopped_) return;
        thread_ = std::thread([this] { Run(); });
        started_.store(true);
    }

    void Stop() {
        std::thread t;
        {
            std::lock_guard lock(mutex_);
            stopped_ = true;
            t = std::move(thread_);
        }
        cv_.notify_all();
        if (t.joinable()) t.join();
#ifdef _WIN32
        for (HANDLE h : {game_.handle, cp_.handle, worker_.handle})
            if (h) CloseHandle(h);
        for (HANDLE h : retired_) CloseHandle(h);
        retired_.clear();
        game_.handle = cp_.handle = worker_.handle = nullptr;
#endif
    }

#ifdef _WIN32
    // the game thread, from its own frame (it moves from RB3's splash thread
    // to its main thread at boot), and the native renderer's worker, from
    // its own start; a handle replaced is kept open until Stop, as a sample
    // may be using it
    void SetThread(bool worker) {
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SUSPEND_RESUME |
                                  THREAD_GET_CONTEXT,
                              FALSE, GetCurrentThreadId());
        std::lock_guard lock(mutex_);
        Sampled& t = worker ? worker_ : game_;
        if (t.handle) retired_.push_back(t.handle);
        t.handle = h;
    }
#elif defined(__linux__)
    // the calling thread, as the game's or the worker's (see above)
    void SetThread(bool worker) {
        const int tid = Tid();
        std::lock_guard lock(mutex_);
        (worker ? worker_tid_ : game_tid_) = tid;
    }
#endif

    void Ended(const LongFrame& f) {
        {
            std::lock_guard lock(mutex_);
            ended_ = f;
            has_ended_ = true;
        }
        cv_.notify_all();
    }

 private:
    void Run() {
        bool watching = false;
        int64_t watched = 0, next_sample = 0, last_log = 0;
        uint32_t left_out = 0;
        Snapshot at_start;
        Samples samples;
        while (true) {
            LongFrame ended;
            bool has_ended = false;
            {
                std::unique_lock lock(mutex_);
                cv_.wait_for(lock, kPoll, [this] { return stopped_ || has_ended_; });
                if (stopped_) return;
                has_ended = std::exchange(has_ended_, false);
                ended = ended_;
            }
            const int32_t threshold_ms = REXCVAR_GET(game_stall_log_ms);
            if (threshold_ms <= 0) {
                watching = false;
                continue;
            }
            const int64_t now = NowNs();
            CheckPaints(now);
            const int64_t end = g_end.load(std::memory_order_relaxed);
            // a frame past half the threshold: what's known as it starts
            // being watched, and its stacks from then on, kept if it ends
            // past the threshold (the watcher's look every kPoll would miss
            // one that only just does)
            if (!watching && !has_ended && end && now - end > int64_t(threshold_ms) * 500'000) {
                watching = true;
                watched = end;
                at_start = Take(now);
                samples.game.clear();
                samples.cp.clear();
                samples.worker.clear();
                next_sample = now;
            }
            if (watching && !has_ended && end == watched && now >= next_sample &&
                samples.game.size() < size_t(kMaxSamples)) {
                Sample(samples);
                next_sample = now + kSampleEveryNs;
            }
            if (!has_ended) {
                // the frame watched ended under the threshold
                if (watching && end != watched) watching = false;
                continue;
            }
            const bool matched = watching && ended.start == watched;
            watching = false;
            if (last_log && now - last_log < kLogEveryNs) {
                left_out++;
                continue;
            }
            last_log = now;
            Log(ended, matched ? &at_start : nullptr, matched ? Take(now) : Snapshot{},
                samples, left_out);
            left_out = 0;
        }
    }

    Snapshot Take(int64_t now) {
        Snapshot s;
        s.ns = now;
        s.worker = g_worker.load(std::memory_order_relaxed);
        s.worker_since = g_worker_since.load(std::memory_order_relaxed);
#ifdef _WIN32
        {
            std::lock_guard lock(mutex_);
            s.game_cpu_ms = CpuMs(game_.handle);
            s.game_thread = game_.handle;
        }
        if (!cp_tried_) {
            cp_tried_ = true;
            cp_.handle = OpenCpThread();
        }
        s.cp_cpu_ms = CpuMs(cp_.handle);
        IO_COUNTERS io{};
        if (GetProcessIoCounters(GetCurrentProcess(), &io)) {
            s.read_bytes = io.ReadTransferCount;
            s.write_bytes = io.WriteTransferCount;
            s.read_ops = io.ReadOperationCount;
            s.write_ops = io.WriteOperationCount;
            s.other_ops = io.OtherOperationCount;
        }
        PROCESS_MEMORY_COUNTERS_EX mem{};
        mem.cb = sizeof(mem);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(),
                                    reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem))) {
            s.page_faults = mem.PageFaultCount;
            s.private_mb = mem.PrivateUsage >> 20;
        }
#elif defined(__linux__)
        {
            std::lock_guard lock(mutex_);
            s.game_cpu_ms = TaskCpuMs(game_tid_);
            s.game_thread = reinterpret_cast<const void*>(intptr_t(game_tid_));
        }
        // looked for until found: it may not have started at the first stall
        if (!cp_tid_)
            cp_tid_ = FindTask(band3::render::sync_gpu::NativeOnly() ? "band3 GPU sync"
                                                                     : "GPU Commands");
        s.cp_cpu_ms = TaskCpuMs(cp_tid_);
        const proc_stats::Io io = proc_stats::ParseIo(ReadSmall("/proc/self/io"));
        if (io.ok) {
            s.read_bytes = io.rchar;
            s.write_bytes = io.wchar;
            s.read_ops = io.syscr;
            s.write_ops = io.syscw;
            s.storage_read = io.read_bytes;
            s.storage_write = io.write_bytes;
        }
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) == 0) {
            s.page_faults = uint64_t(usage.ru_minflt) + uint64_t(usage.ru_majflt);
            s.major_faults = uint64_t(usage.ru_majflt);
        }
        const int64_t anon_kb = proc_stats::StatusKb(ReadSmall("/proc/self/status"), "RssAnon");
        if (anon_kb >= 0) s.private_mb = uint64_t(anon_kb) >> 10;
#endif
        return s;
    }

    // The paint watchdog (stall_watch.h), each poll: a gap in the window's
    // paints is watched from 1 s, warned of at 5 s and each minute after, and
    // noted when it ends; a window that wants no paints owes none.
    void CheckPaints(int64_t now) {
        const int64_t paint = g_paint.load(std::memory_order_relaxed);
        if (!g_paints_wanted.load(std::memory_order_relaxed) || !paint) {
            gap_paint_ = 0;
            gap_warned_ = false;
            return;
        }
        if (gap_paint_) {
            if (paint != gap_paint_) {
                if (gap_warned_)
                    REXLOG_INFO("paint watchdog: the window is painted again, after {:.1f} s "
                                "without a paint",
                                double(paint - gap_start_) / 1e9);
                gap_paint_ = 0;
                gap_warned_ = false;
            } else if (now >= gap_next_) {
                WarnNoPaint(now);
            }
            return;
        }
        // a window restored owes paints from then, not from before it hid
        const int64_t owed = std::max(paint, g_wanted_since.load(std::memory_order_relaxed));
        const int64_t end = g_end.load(std::memory_order_relaxed);
        if (now - owed > kPaintGapWatchNs && end && now - end < kGameRunsNs) {
            gap_paint_ = paint;
            gap_start_ = owed;
            gap_warned_ = false;
            gap_next_ = owed + kPaintGapWarnNs;
            gap_from_ns_ = now;
            gap_from_frames_ = g_frames.load(std::memory_order_relaxed);
            gap_from_ui_cpu_ = UiCpuMs();
        }
    }

    static double UiCpuMs() {
#ifdef __linux__
        return TaskCpuMs(g_ui_tid.load(std::memory_order_relaxed));
#else
        return -1;
#endif
    }

    // what the thread that paints is doing, for the warning; empty where
    // that can't be asked
    std::string UiThread(int64_t now) {
        std::string out;
#ifdef __linux__
        const int tid = g_ui_tid.load(std::memory_order_relaxed);
        if (tid <= 0) return out;
        const char state = proc_stats::StatState(TaskFile(tid, "stat"));
        const std::string call = TaskFile(tid, "syscall");
        const int64_t number = proc_stats::SyscallNumber(call);
        std::string in;
        if (number >= 0) {
            const char* name = SyscallName(number);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "system call %lld%s%s%s",
                          static_cast<long long>(number), name ? " (" : "", name ? name : "",
                          name ? ")" : "");
            in = buf;
        } else {
            in = call.rfind("running", 0) == 0 ? "no system call (running)"
                                               : "a system call unknown";
        }
        const std::string wchan_text = TaskFile(tid, "wchan");
        const std::string wchan(proc_stats::CommName(wchan_text));
        const double cpu = UiCpuMs();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "; the UI thread (%d), which paints: state %c, in %s%s%s, CPU %s over the "
                      "last %.1f s",
                      tid, state ? state : '?', in.c_str(),
                      wchan.empty() || wchan == "0" ? "" : ", waiting in ",
                      wchan.empty() || wchan == "0" ? "" : wchan.c_str(),
                      CpuText(cpu >= 0 && gap_from_ui_cpu_ >= 0 ? cpu - gap_from_ui_cpu_ : -1)
                          .c_str(),
                      double(now - gap_from_ns_) / 1e9);
        out = buf;
#else
        (void)now;
#endif
        return out;
    }

    void WarnNoPaint(int64_t now) {
        const int64_t end = g_end.load(std::memory_order_relaxed);
        // the game stopped too (a debugger, a stall of its own): wait for it
        if (!end || now - end >= kGameRunsNs) {
            gap_next_ = now + kPaintGapWatchNs;
            return;
        }
        const uint64_t frames = g_frames.load(std::memory_order_relaxed);
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "paint watchdog: %s for %.1f s while the game runs (%llu game frames in "
                      "the last %.1f s) and the window wants paints",
                      gap_warned_ ? "still no paint" : "no paint",
                      double(now - gap_start_) / 1e9,
                      static_cast<unsigned long long>(frames - gap_from_frames_),
                      double(now - gap_from_ns_) / 1e9);
        std::string text = buf;
        text += UiThread(now);
        text += "; the native renderer's worker ";
        text += WorkerName(g_worker.load(std::memory_order_relaxed));
        if (!gap_warned_)
            text += ". A compositor gone (gamescope's crash on 2026-11-27) or a paint stuck in "
                    "the driver leaves the game running with no picture";
        REXLOG_WARN("{}", text);
        gap_warned_ = true;
        gap_next_ = now + kPaintGapRepeatNs;
        gap_from_ns_ = now;
        gap_from_frames_ = frames;
        gap_from_ui_cpu_ = UiCpuMs();
    }

    void Sample(Samples& samples) {
#ifdef _WIN32
        Sampled game, worker;
        {
            std::lock_guard lock(mutex_);
            game.handle = game_.handle;
            worker.handle = worker_.handle;
        }
        samples.game.push_back(SampleStack(game));
        if (cp_.handle) samples.cp.push_back(SampleStack(cp_));
        if (worker.handle) samples.worker.push_back(SampleStack(worker));
#else
        (void)samples;
#endif
    }

    // the distinct stacks among `stacks`, most seen first
    static std::string Stacks(const char* thread, const std::vector<Stack>& stacks) {
        std::string out;
#ifdef _WIN32
        std::vector<std::pair<int, const Stack*>> distinct;
        for (const Stack& s : stacks) {
            bool found = false;
            for (auto& [n, d] : distinct) {
                if (d->n == s.n && std::memcmp(d->pc, s.pc, sizeof(uint64_t) * s.n) == 0) {
                    n++;
                    found = true;
                    break;
                }
            }
            if (!found) distinct.emplace_back(1, &s);
        }
        std::stable_sort(distinct.begin(), distinct.end(),
                         [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [n, s] : distinct) {
            char head[96];
            std::snprintf(head, sizeof(head), "\n  %s, %d of %zu samples:", thread, n,
                          stacks.size());
            out += head;
            for (int i = 0; i < s->n; i++) out += (i ? " < " : " ") + Frame(s->pc[i]);
        }
#else
        (void)thread;
        (void)stacks;
#endif
        return out;
    }

    void Log(const LongFrame& f, const Snapshot* from, const Snapshot& to,
             const Samples& samples, uint32_t left_out) {
        auto ms = [](int64_t a, int64_t b) { return a && b && b >= a ? (b - a) / 1e6 : 0.0; };
        char buf[768];
        std::snprintf(buf, sizeof(buf),
                      "game stall: frame %llu took %.1f ms (game %.1f, its Present %.1f, capture "
                      "%.1f, frame cap %.1f, after %.1f)",
                      static_cast<unsigned long long>(f.frame), ms(f.start, f.end),
                      ms(f.start, f.begin), ms(f.begin, f.present), ms(f.present, f.finish),
                      ms(f.finish, f.pace), ms(f.pace, f.end));
        std::string text = buf;
        if (from) {
            // -1: unknown, or another thread's by the end
            auto cpu = [](double a, double b) { return a >= 0 && b >= 0 ? b - a : -1.0; };
            const double game_cpu = from->game_thread == to.game_thread
                                        ? cpu(from->game_cpu_ms, to.game_cpu_ms)
                                        : -1.0;
#ifdef __linux__
            // read and write are every read and write, as Windows' counters
            // are, with what of them reached storage; faults, minor and major
            // (a major one read a page from storage)
            std::snprintf(
                buf, sizeof(buf),
                "; over its last %.1f ms: game thread CPU %s, GPU commands thread CPU %s, read "
                "%llu KB in %llu ops (%llu KB from storage), wrote %llu KB in %llu ops (%llu KB "
                "to storage), %llu page faults (%llu major), %llu MB anonymous resident; the "
                "native renderer's worker %s for %.1f ms as it started, %s now",
                (to.ns - from->ns) / 1e6, CpuText(game_cpu).c_str(),
                CpuText(cpu(from->cp_cpu_ms, to.cp_cpu_ms)).c_str(),
                static_cast<unsigned long long>((to.read_bytes - from->read_bytes) >> 10),
                static_cast<unsigned long long>(to.read_ops - from->read_ops),
                static_cast<unsigned long long>((to.storage_read - from->storage_read) >> 10),
                static_cast<unsigned long long>((to.write_bytes - from->write_bytes) >> 10),
                static_cast<unsigned long long>(to.write_ops - from->write_ops),
                static_cast<unsigned long long>((to.storage_write - from->storage_write) >> 10),
                static_cast<unsigned long long>(to.page_faults - from->page_faults),
                static_cast<unsigned long long>(to.major_faults - from->major_faults),
                static_cast<unsigned long long>(to.private_mb), WorkerName(from->worker),
                from->worker_since ? (from->ns - from->worker_since) / 1e6 : 0.0,
                WorkerName(to.worker));
#else
            std::snprintf(
                buf, sizeof(buf),
                "; over its last %.1f ms: game thread CPU %.1f ms, GPU commands thread CPU "
                "%.1f ms, read %llu KB in %llu ops, wrote %llu KB in %llu ops, %llu other I/O, "
                "%llu page faults, %llu MB private; the native renderer's worker %s for %.1f "
                "ms as it started, %s now",
                (to.ns - from->ns) / 1e6, game_cpu,
                cpu(from->cp_cpu_ms, to.cp_cpu_ms),
                static_cast<unsigned long long>((to.read_bytes - from->read_bytes) >> 10),
                static_cast<unsigned long long>(to.read_ops - from->read_ops),
                static_cast<unsigned long long>((to.write_bytes - from->write_bytes) >> 10),
                static_cast<unsigned long long>(to.write_ops - from->write_ops),
                static_cast<unsigned long long>(to.other_ops - from->other_ops),
                static_cast<unsigned long long>(to.page_faults - from->page_faults),
                static_cast<unsigned long long>(to.private_mb), WorkerName(from->worker),
                from->worker_since ? (from->ns - from->worker_since) / 1e6 : 0.0,
                WorkerName(to.worker));
#endif
            text += buf;
            text += Stacks("game thread", samples.game);
            text += Stacks("GPU commands thread", samples.cp);
            text += Stacks("native renderer's worker", samples.worker);
        } else {
            text += "; not watched (the watcher missed it)";
        }
        if (left_out) {
            std::snprintf(buf, sizeof(buf), "\n  (%u more since the last one logged)", left_out);
            text += buf;
        }
        REXLOG_WARN("{}", text);
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread thread_;
    std::atomic<bool> started_{false};
    bool stopped_ = false;
    LongFrame ended_;
    bool has_ended_ = false;
#ifdef _WIN32
    Sampled game_, worker_;  // under mutex_
    std::vector<HANDLE> retired_;
    Sampled cp_;    // the watcher's
    bool cp_tried_ = false;
#elif defined(__linux__)
    int game_tid_ = 0, worker_tid_ = 0;  // under mutex_
    int cp_tid_ = 0;                     // the watcher's
#endif
    // the paint watchdog's gap (the watcher's): the last paint before it (0
    // none), whether it was warned of, when next to say so, and the frames
    // and the UI thread's CPU at the start of what the next warning covers
    // (gap_start_: the paint, or the restore, the gap is counted from)
    int64_t gap_paint_ = 0, gap_start_ = 0, gap_next_ = 0, gap_from_ns_ = 0;
    bool gap_warned_ = false;
    uint64_t gap_from_frames_ = 0;
    double gap_from_ui_cpu_ = -1;
};

}  // namespace

void PresentBegin() { g_begin.store(NowNs(), std::memory_order_relaxed); }
void PresentDone() { g_present.store(NowNs(), std::memory_order_relaxed); }
void FinishDone() { g_finish.store(NowNs(), std::memory_order_relaxed); }
void PaceDone() { g_pace.store(NowNs(), std::memory_order_relaxed); }

void FrameEnd() {
    const int64_t now = NowNs();
    const int64_t start = g_end.exchange(now, std::memory_order_relaxed);
    const uint64_t frame = g_frames.fetch_add(1, std::memory_order_relaxed) + 1;
    const int32_t threshold_ms = REXCVAR_GET(game_stall_log_ms);
    if (threshold_ms <= 0) return;
    Watcher& w = Watcher::Get();
    w.EnsureStarted();
#ifdef _WIN32
    static std::atomic<DWORD> game_tid{0};
    if (const DWORD tid = GetCurrentThreadId(); tid != game_tid.load(std::memory_order_relaxed)) {
        game_tid.store(tid, std::memory_order_relaxed);
        w.SetThread(false);
    }
#elif defined(__linux__)
    static std::atomic<int> game_tid{0};
    thread_local const int tid = Tid();
    if (tid != game_tid.load(std::memory_order_relaxed)) {
        game_tid.store(tid, std::memory_order_relaxed);
        w.SetThread(false);
    }
#endif
    if (!start || now - start <= int64_t(threshold_ms) * 1'000'000) return;
    LongFrame f;
    f.frame = frame;
    f.start = start;
    f.begin = g_begin.load(std::memory_order_relaxed);
    f.present = g_present.load(std::memory_order_relaxed);
    f.finish = g_finish.load(std::memory_order_relaxed);
    f.pace = g_pace.load(std::memory_order_relaxed);
    f.end = now;
    w.Ended(f);
}

void SetWorker(Worker w) {
    if (g_worker.exchange(int(w), std::memory_order_relaxed) != int(w))
        g_worker_since.store(NowNs(), std::memory_order_relaxed);
}

void SetWorkerThread() {
#if defined(_WIN32) || defined(__linux__)
    Watcher::Get().SetThread(true);
#endif
}

void Painted() { g_paint.store(NowNs(), std::memory_order_relaxed); }

void PaintsWanted(bool wanted) {
    if (wanted && !g_paints_wanted.load(std::memory_order_relaxed))
        g_wanted_since.store(NowNs(), std::memory_order_relaxed);
    g_paints_wanted.store(wanted, std::memory_order_relaxed);
#ifdef __linux__
    thread_local const int tid = Tid();
    g_ui_tid.store(tid, std::memory_order_relaxed);
#endif
}

void Stop() { Watcher::Get().Stop(); }

}  // namespace band3::stall_watch
