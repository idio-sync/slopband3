#include "src/gpu_clock_watch.h"

#include "src/Video/child_process.h"
#include "src/notices.h"
#include "src/settings.h"
#include "src/steam_deck.h"

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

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

// SteamOS's manager, which sets the GPU's mode and clock for whoever's logged
// in: a property, its type and its value follow
constexpr const char* kSetProperty =
    "busctl --user --timeout=2 set-property com.steampowered.SteamOSManager1 "
    "/com/steampowered/SteamOSManager1 com.steampowered.SteamOSManager1.GpuPerformanceLevel1 ";

// the commands that put the GPU in `level`, at `mhz` if that's manual (a clock
// is refused in any other)
std::string SetCommands(const std::string& level, int mhz) {
    std::string out = std::string(kSetProperty) + "GpuPerformanceLevel s " + level;
    if (level == "manual" && mhz > 0)
        out += " && " + std::string(kSetProperty) + "ManualGpuClock u " + std::to_string(mhz);
    return out;
}

// runs them; what they printed if they failed, else empty
std::string RunCommands(const std::string& commands) {
    std::string said;
    const auto r = video::RunProcess("/bin/sh", {"-c", commands}, [&](std::string_view line) {
        if (!said.empty()) said += "; ";
        said += line;
    });
    if (!r.started) return r.error;
    if (r.exit_code == 0) return {};
    return said.empty() ? std::format("exit code {}", r.exit_code) : said;
}

// A shell that waits for band3 to end, however it ends (closing the window
// exits at once, and a crash runs nothing of band3's), and puts the GPU back.
// It ignores the signals Steam ends a game with. 0 if it couldn't start.
pid_t StartGiveBack(const std::string& commands) {
    std::string script = std::format(
        "trap '' TERM HUP INT; tail --pid={} -s 0.2 -f /dev/null; {}", getpid(), commands);
    std::vector<std::string> env_text;
    for (char** e = environ; e && *e; e++) {
        std::string entry(*e);
        if (entry.starts_with("LD_PRELOAD=")) {
            entry = video::WithoutSteamOverlay(std::string_view(entry).substr(11));
            if (entry.empty()) continue;
            entry = "LD_PRELOAD=" + entry;
        }
        env_text.push_back(std::move(entry));
    }
    std::vector<char*> env;
    for (std::string& e : env_text) env.push_back(e.data());
    env.push_back(nullptr);
    char sh[] = "/bin/sh", c[] = "-c";
    char* argv[] = {sh, c, script.data(), nullptr};
    // a group of its own, to end it and its tail together
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);
    pid_t child = 0;
    const int e = posix_spawn(&child, sh, nullptr, &attr, argv, env.data());
    posix_spawnattr_destroy(&attr);
    return e == 0 ? child : 0;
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
    std::string Level() const { return ReadSmall(gpu_ / "power_dpm_force_performance_level"); }

    // the gpu_clock setting: a look a second
    void Keep(const Sample& s) {
        const int want = REXCVAR_GET(gpu_clock);
        switch (keeper_.Look(want, s)) {
            case ClockKeeper::Action::kApply: {
                if (put_back_.empty()) {
                    const std::string level = Level();
                    put_back_ = SetCommands(level.empty() ? "auto" : level, s.min_mhz);
                    give_back_ = StartGiveBack(put_back_);
                    if (!give_back_) {
                        // without it the GPU would stay locked after band3
                        REXLOG_WARN("gpu clock: couldn't start the shell that puts the GPU back as band3 ends");
                    }
                    REXLOG_INFO("gpu clock: gpu_clock is {} MHz and the GPU is in {}: setting it", want, level);
                }
                error_ = RunCommands(SetCommands("manual", want));
                break;
            }
            case ClockKeeper::Action::kHeld:
                REXLOG_INFO("gpu clock: held at {} MHz", want);
                break;
            case ClockKeeper::Action::kFailed:
                REXLOG_WARN("gpu clock: couldn't set {} MHz (the GPU is in {}, lowest clock {} MHz): {}", want,
                            Level(), s.min_mhz, error_.empty() ? "SteamOS took it, but the GPU didn't" : error_);
                notices::Post({
                    .key = "gpu clock",
                    .title = "GPU clock not set",
                    .line = std::format("SteamOS didn't set the GPU to {} MHz, so its clock may vary. band3 "
                                        "keeps trying.",
                                        want),
                });
                break;
            case ClockKeeper::Action::kRestore: {
                if (give_back_) {
                    kill(-give_back_, SIGKILL);
                    waitpid(give_back_, nullptr, 0);
                    give_back_ = 0;
                }
                const std::string error = RunCommands(put_back_);
                if (error.empty())
                    REXLOG_INFO("gpu clock: gpu_clock is off, the GPU is back in {}", Level());
                else
                    REXLOG_WARN("gpu clock: couldn't put the GPU back: {}", error);
                put_back_.clear();
                break;
            }
            case ClockKeeper::Action::kNone:
                break;
        }
    }

    Sample Look() {
        Sample s;
        s.manual = Level() == "manual";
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
        // a folder standing in for the GPU isn't what SteamOS would set
        const bool keep = !std::getenv("BAND3_GPU_CLOCK_WATCH_DEVICE");
        // the first look for gpu_clock after 3 s: a band3 that started this one
        // (a relaunch) has put the GPU back by then
        int until_keep = 12;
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
            if (keep && --until_keep <= 0) {
                until_keep = 4;
                Keep(s);
            }
            lock.lock();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    std::thread thread_;
    std::filesystem::path gpu_, hwmon_;
    // the thread's: gpu_clock
    ClockKeeper keeper_;
    std::string put_back_;  // the commands that undo it, once band3 has changed the GPU
    pid_t give_back_ = 0;   // the shell that runs them as band3 ends
    std::string error_;     // what the last try printed if it failed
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
