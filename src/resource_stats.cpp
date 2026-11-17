#include "resource_stats.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#else
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#endif

namespace band3::resources {

namespace {

using Clock = std::chrono::steady_clock;

// the sampler stops once nothing has asked for this long
constexpr auto kKeepFor = std::chrono::seconds(3);
constexpr auto kEvery = std::chrono::seconds(1);

#ifdef _WIN32

// band3's GPU engines' utilisation and its GPU memory, from the counters
// Task Manager reads. The counters' instances are named after the process and
// its engines ("pid_1234_luid_..._eng_0_engtype_3D"), and engines appear as
// the process first uses them, so the query is made again now and then to see
// new ones.
class GpuCounters {
public:
    ~GpuCounters() { Close(); }

    // collects; the utilisation needs two collections, so the first sample
    // after (re)opening has none
    void Sample(Stats& out) {
        if (!query_ || ++samples_ > kReopenEvery) Open();
        if (!query_ || PdhCollectQueryData(query_) != ERROR_SUCCESS) return;
        if (!fresh_) {
            // the busiest engine (3D, compute, copy, video...) is the load, as
            // Task Manager's GPU column has it
            double busiest = -1;
            ForEach(engines_, PDH_FMT_DOUBLE, [&](const PDH_FMT_COUNTERVALUE_ITEM_W& item) {
                busiest = std::max(busiest, item.FmtValue.doubleValue);
            });
            if (busiest >= 0) out.gpu_percent = std::min(busiest, 100.0);
        }
        fresh_ = false;
        // dedicated and shared, as Task Manager's GPU memory totals them
        uint64_t memory = 0;
        for (PDH_HCOUNTER counter : {dedicated_, shared_}) {
            ForEach(counter, PDH_FMT_LARGE, [&](const PDH_FMT_COUNTERVALUE_ITEM_W& item) {
                if (item.FmtValue.largeValue > 0) memory += uint64_t(item.FmtValue.largeValue);
            });
        }
        out.gpu_memory_bytes = memory;
    }

private:
    static constexpr int kReopenEvery = 15;

    void Open() {
        Close();
        samples_ = 0;
        fresh_ = true;
        if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
            query_ = nullptr;
            return;
        }
        const std::wstring pid = std::to_wstring(GetCurrentProcessId());
        const std::wstring engines = L"\\GPU Engine(pid_" + pid + L"_*)\\Utilization Percentage";
        const std::wstring memory = L"\\GPU Process Memory(pid_" + pid + L"_*)\\";
        const auto add = [&](const std::wstring& path, PDH_HCOUNTER& counter) {
            if (PdhAddEnglishCounterW(query_, path.c_str(), 0, &counter) != ERROR_SUCCESS) counter = nullptr;
        };
        add(engines, engines_);
        add(memory + L"Dedicated Usage", dedicated_);
        add(memory + L"Shared Usage", shared_);
        if (!engines_ && !dedicated_ && !shared_) Close();
    }

    void Close() {
        if (query_) PdhCloseQuery(query_);
        query_ = nullptr;
        engines_ = dedicated_ = shared_ = nullptr;
    }

    template <typename Fn>
    void ForEach(PDH_HCOUNTER counter, DWORD format, Fn&& fn) {
        if (!counter) return;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter, format, &bytes, &count, nullptr) != PDH_MORE_DATA) return;
        buffer_.resize(bytes);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data());
        if (PdhGetFormattedCounterArrayW(counter, format, &bytes, &count, items) != ERROR_SUCCESS) return;
        for (DWORD i = 0; i < count; ++i) {
            const DWORD status = items[i].FmtValue.CStatus;
            if (status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA) fn(items[i]);
        }
    }

    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER engines_ = nullptr;
    PDH_HCOUNTER dedicated_ = nullptr;
    PDH_HCOUNTER shared_ = nullptr;
    int samples_ = 0;
    bool fresh_ = true;
    std::vector<unsigned char> buffer_;
};

class Probe {
public:
    Stats Sample() {
        Stats out;
        const auto now = Clock::now();
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
            const uint64_t cpu = Ticks(kernel) + Ticks(user);  // 100 ns
            if (have_cpu_) {
                const double wall = std::chrono::duration<double>(now - cpu_at_).count();
                const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
                if (wall > 0) out.cpu_percent = std::clamp((cpu - cpu_) * 1e-7 / (wall * cores) * 100, 0.0, 100.0);
            }
            cpu_ = cpu;
            cpu_at_ = now;
            have_cpu_ = true;
        }
        PROCESS_MEMORY_COUNTERS memory{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) out.ram_bytes = memory.WorkingSetSize;
        gpu_.Sample(out);
        return out;
    }

private:
    static uint64_t Ticks(const FILETIME& t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

    bool have_cpu_ = false;
    uint64_t cpu_ = 0;
    Clock::time_point cpu_at_;
    GpuCounters gpu_;
};

#else

double ReadNumber(const std::filesystem::path& path) {
    std::ifstream in(path);
    double v = -1;
    if (!(in >> v)) return -1;
    return v;
}

// the first amdgpu card's device folder (gpu_busy_percent is amdgpu's), or empty
std::filesystem::path FindAmdGpu() {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/sys/class/drm", ec)) {
        const std::string name = e.path().filename().string();
        if (!name.starts_with("card") || name.find('-') != std::string::npos) continue;
        const fs::path dev = e.path() / "device";
        if (fs::exists(dev / "gpu_busy_percent", ec)) return dev;
    }
    return {};
}

class Probe {
public:
    Probe() : gpu_(FindAmdGpu()) {}

    Stats Sample() {
        Stats out;
        const auto now = Clock::now();
        if (const double ticks = ProcessTicks(); ticks >= 0) {
            if (have_cpu_) {
                const double wall = std::chrono::duration<double>(now - cpu_at_).count();
                const long hz = sysconf(_SC_CLK_TCK);
                const long cores = std::max(1L, sysconf(_SC_NPROCESSORS_ONLN));
                if (wall > 0 && hz > 0) {
                    out.cpu_percent = std::clamp((ticks - cpu_) / double(hz) / (wall * double(cores)) * 100, 0.0, 100.0);
                }
            }
            cpu_ = ticks;
            cpu_at_ = now;
            have_cpu_ = true;
        }
        {
            std::ifstream statm("/proc/self/statm");
            uint64_t size = 0, resident = 0;
            if (statm >> size >> resident) out.ram_bytes = resident * uint64_t(sysconf(_SC_PAGESIZE));
        }
        if (!gpu_.empty()) {
            out.gpu_percent = ReadNumber(gpu_ / "gpu_busy_percent");
            // VRAM and GTT: the Steam Deck's GPU keeps most of its memory in GTT
            const double used = std::max(ReadNumber(gpu_ / "mem_info_vram_used"), 0.0) +
                                std::max(ReadNumber(gpu_ / "mem_info_gtt_used"), 0.0);
            if (used > 0) out.gpu_memory_bytes = uint64_t(used);
        }
        return out;
    }

private:
    // utime + stime from /proc/self/stat (fields 14 and 15, after the
    // command's name in parentheses, which may have spaces); -1 unread
    static double ProcessTicks() {
        std::ifstream in("/proc/self/stat");
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const size_t close = text.rfind(')');
        if (close == std::string::npos) return -1;
        std::istringstream rest(text.substr(close + 2));
        std::string field;
        // the fields after the name start at the 3rd (state); utime is the 14th
        for (int i = 3; i < 14; ++i) {
            if (!(rest >> field)) return -1;
        }
        double utime = 0, stime = 0;
        if (!(rest >> utime >> stime)) return -1;
        return utime + stime;
    }

    std::filesystem::path gpu_;
    bool have_cpu_ = false;
    double cpu_ = 0;
    Clock::time_point cpu_at_;
};

#endif

// shared with the sampler's thread, which is detached: left alive at exit
// (the SDK ends the process without a shutdown)
struct Sampler {
    std::mutex mutex;
    Stats latest;
    Clock::time_point wanted;
    bool running = false;
};

Sampler& TheSampler() {
    static Sampler* sampler = new Sampler;
    return *sampler;
}

void Run() {
    Sampler& s = TheSampler();
    Probe probe;
    for (;;) {
        const Stats stats = probe.Sample();
        {
            std::lock_guard lock(s.mutex);
            if (Clock::now() - s.wanted > kKeepFor) {
                s.latest = {};
                s.running = false;
                return;
            }
            s.latest = stats;
        }
        std::this_thread::sleep_for(kEvery);
    }
}

}  // namespace

Stats Latest() {
    Sampler& s = TheSampler();
    std::lock_guard lock(s.mutex);
    s.wanted = Clock::now();
    if (!s.running) {
        s.running = true;
        std::thread(Run).detach();
    }
    return s.latest;
}

}  // namespace band3::resources
