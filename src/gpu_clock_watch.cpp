#include "src/gpu_clock_watch.h"

#include "src/notices.h"
#include "src/steam_deck.h"

#include <rex/logging.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <thread>

namespace band3::gpu_clock_watch {

namespace {

#ifdef __linux__
std::string ReadSmall(const std::filesystem::path& p) {
    std::FILE* f = std::fopen(p.string().c_str(), "rb");
    if (!f) return {};
    char buf[1024];
    const size_t n = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

double ReadNumber(const std::filesystem::path& p) {
    const std::string s = ReadSmall(p);
    if (s.empty()) return -1;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? -1 : v;
}

class Watcher {
 public:
    void Start() {
        std::lock_guard lock(mutex_);
        if (thread_.joinable()) return;
        namespace fs = std::filesystem;
        std::error_code ec;
        // a folder standing in for the GPU's sysfs device, with the same
        // files and hwmon/<name>/freq1_input: to see the banner without a stuck GPU
        if (const char* dev = std::getenv("BAND3_GPU_CLOCK_WATCH_DEVICE")) gpu_ = dev;
        for (int i = 0; i < 8 && gpu_.empty(); i++) {
            const fs::path dev = "/sys/class/drm/card" + std::to_string(i) + "/device";
            if (fs::exists(dev / "gpu_busy_percent", ec) && fs::exists(dev / "power_dpm_force_performance_level", ec))
                gpu_ = dev;
        }
        if (gpu_.empty()) return;
        for (const auto& e : fs::directory_iterator(gpu_ / "hwmon", ec))
            if (hwmon_.empty() && fs::exists(e.path() / "freq1_input", ec)) hwmon_ = e.path();
        if (hwmon_.empty()) return;
        stop_ = false;
        thread_ = std::thread([this] { Run(); });
    }

    void Stop() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

 private:
    Sample Look() {
        Sample s;
        s.manual = ReadSmall(gpu_ / "power_dpm_force_performance_level") == "manual";
        // pp_od_clk_voltage only means something in manual mode
        if (s.manual)
            if (const auto range = ParseOdSclk(ReadSmall(gpu_ / "pp_od_clk_voltage"))) s.min_mhz = range->first;
        const double hz = ReadNumber(hwmon_ / "freq1_input");
        if (hz > 0) s.mhz = hz / 1e6;
        s.busy = ReadNumber(gpu_ / "gpu_busy_percent");
        return s;
    }

    void Run() {
        Detector detector;
        const bool deck = steam_deck::IsSteamDeck();
        std::unique_lock lock(mutex_);
        while (!wake_.wait_for(lock, std::chrono::milliseconds(250), [this] { return stop_; })) {
            lock.unlock();
            const Sample s = Look();
            switch (detector.Add(s)) {
                case Detector::Event::kStuck: {
                    REXLOG_WARN("gpu clock: running at {:.0f} MHz, {:.0f}% busy, below its manual lowest clock "
                                "of {} MHz ({}); the game runs slowly until it's back",
                                s.mhz, s.busy, s.min_mhz, gpu_.string());
                    notices::Post({
                        .key = "gpu clock",
                        .title = std::format("GPU stuck at {:.0f} MHz", s.mhz),
                        .line = deck ? std::format("Manual GPU Clock is {} MHz, but the GPU isn't following it, so "
                                                   "the game will run slowly. Turn Manual GPU Clock off and on in "
                                                   "Quick Access > Performance, or restart the Deck.",
                                                   s.min_mhz)
                                     : std::format("The GPU's manual clock is {} MHz, but it runs at {:.0f}, so "
                                                   "the game will run slowly. Set the clock again, or restart.",
                                                   s.min_mhz, s.mhz),
                    });
                    break;
                }
                case Detector::Event::kBack:
                    if (s.manual) {
                        REXLOG_INFO("gpu clock: back to {:.0f} MHz (lowest {} MHz)", s.mhz, s.min_mhz);
                        notices::Post({.key = "gpu clock",
                                       .title = "GPU clock",
                                       .line = std::format("Back to {:.0f} MHz.", s.mhz)});
                    } else {
                        // the manual clock turned off: the GPU sets its own clock again
                        REXLOG_INFO("gpu clock: manual clock off (was {} MHz), now {:.0f} MHz", detector.StuckMin(),
                                    s.mhz);
                        notices::Post({.key = "gpu clock",
                                       .title = "GPU clock",
                                       .line = "Manual GPU Clock is off: the GPU sets its own clock again."});
                    }
                    break;
                case Detector::Event::kNone:
                    break;
            }
            lock.lock();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::thread thread_;
    std::filesystem::path gpu_, hwmon_;
};

Watcher& TheWatcher() {
    static Watcher watcher;
    return watcher;
}
#endif

}  // namespace

void Start() {
#ifdef __linux__
    TheWatcher().Start();
#endif
}

void Stop() {
#ifdef __linux__
    TheWatcher().Stop();
#endif
}

}  // namespace band3::gpu_clock_watch
