#include "src/perf_log.h"

#include "src/Hooks/frame_pacing.h"
#include "src/Render/native_view.h"
#include "src/Render/scene_capture.h"
#include "src/app_folder.h"
#include "src/build_tag.h"
#include "src/settings.h"

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>

#ifdef __linux__
#include <sys/utsname.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace band3::perf_log {
namespace {

using Clock = std::chrono::steady_clock;

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch())
        .count();
}

std::atomic<bool> g_on{false};

// a paint, a frame drawn or a game Present, for the frames file
struct Event {
    enum Type { kPaint, kFrame, kGame } type = kPaint;
    int64_t at = 0;
    // paints: the frame shown (0 none), repeated or skipped before it, and
    // ms since the paint before and from the frame's Present
    uint64_t serial = 0;
    bool native = false, repeat = false;
    uint32_t skipped = 0;
    float interval_ms = 0, latency_ms = 0;
    Frame frame;
};

// filled by the callers, taken each second
struct Pending {
    uint64_t paints = 0, native_paints = 0, shown = 0, repeats = 0, skipped = 0;
    std::vector<double> paint_ms, latency_ms;
    std::vector<Frame> frames;
    std::vector<Event> events;
};

std::mutex g_mutex;
Pending g_pending;
int64_t g_last_paint_ns = 0;
uint64_t g_last_serial = 0;
std::string g_screen;

double Rank(std::vector<double>& v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t i = size_t(std::ceil(p * double(v.size())));
    return v[std::clamp<size_t>(i, 1, v.size()) - 1];
}
double Max(const std::vector<double>& v) {
    return v.empty() ? 0 : *std::max_element(v.begin(), v.end());
}

std::string ReadSmall(const std::filesystem::path& p) {
    std::FILE* f = std::fopen(p.string().c_str(), "rb");
    if (!f) return {};
    char buf[4096];
    const size_t n = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
double ReadNumber(const std::filesystem::path& p, double fallback = -1) {
    const std::string s = ReadSmall(p);
    if (s.empty()) return fallback;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? fallback : v;
}

std::string Csv(std::string s) {
    for (char& c : s)
        if (c == ',' || c == '\n' || c == '"') c = ' ';
    return s;
}

// What Linux says about the machine: the process's threads, the CPUs, the
// GPU (amdgpu's sysfs and hwmon), the battery. Read on the log's thread.
class System {
 public:
    void Find() {
#ifdef __linux__
        namespace fs = std::filesystem;
        std::error_code ec;
        for (int i = 0; i < 8 && gpu_.empty(); i++) {
            const fs::path dev = "/sys/class/drm/card" + std::to_string(i) + "/device";
            if (fs::exists(dev / "gpu_busy_percent", ec)) gpu_ = dev;
        }
        if (!gpu_.empty())
            for (const auto& e : fs::directory_iterator(gpu_ / "hwmon", ec))
                if (hwmon_.empty()) hwmon_ = e.path();
        for (const auto& e : fs::directory_iterator("/sys/class/power_supply", ec))
            if (battery_.empty() && e.path().filename().string().starts_with("BAT"))
                battery_ = e.path();
        ticks_ = double(sysconf(_SC_CLK_TCK));
#endif
    }
    const std::filesystem::path& Gpu() const { return gpu_; }

    // every 100 ms: the GPU's load and clock, which change faster than a second
    void Sample() {
        if (gpu_.empty()) return;
        const double busy = ReadNumber(gpu_ / "gpu_busy_percent");
        if (busy >= 0) {
            busy_sum_ += busy;
            busy_max_ = std::max(busy_max_, busy);
            busy_n_++;
        }
        const double hz = hwmon_.empty() ? -1 : ReadNumber(hwmon_ / "freq1_input");
        if (hz > 0) {
            const double mhz = hz / 1e6;
            mhz_sum_ += mhz;
            mhz_min_ = mhz_n_ ? std::min(mhz_min_, mhz) : mhz;
            mhz_n_++;
        }
    }

    struct Second {
        double proc_cpu = -1, sys_cpu = -1, core_max = -1;  // percent of a core / all / one
        double cpu_mhz_avg = -1, cpu_mhz_max = -1;
        double gpu_busy_avg = -1, gpu_busy_max = -1, gpu_mhz_avg = -1, gpu_mhz_min = -1;
        double gpu_w = -1, gpu_temp = -1;
        std::string perf_level, bat_status;
        double bat_w = -1, rss_mb = -1;
        std::string top_threads;
    };

    Second Take(double seconds) {
        Second s;
        if (busy_n_) {
            s.gpu_busy_avg = busy_sum_ / busy_n_;
            s.gpu_busy_max = busy_max_;
        }
        if (mhz_n_) {
            s.gpu_mhz_avg = mhz_sum_ / mhz_n_;
            s.gpu_mhz_min = mhz_min_;
        }
        busy_sum_ = busy_max_ = mhz_sum_ = mhz_min_ = 0;
        busy_n_ = mhz_n_ = 0;
#ifdef __linux__
        if (!gpu_.empty()) s.perf_level = ReadSmall(gpu_ / "power_dpm_force_performance_level");
        if (!hwmon_.empty()) {
            double uw = ReadNumber(hwmon_ / "power1_average");
            if (uw < 0) uw = ReadNumber(hwmon_ / "power1_input");
            if (uw >= 0) s.gpu_w = uw / 1e6;
            const double mc = ReadNumber(hwmon_ / "temp1_input");
            if (mc >= 0) s.gpu_temp = mc / 1000;
        }
        if (!battery_.empty()) {
            s.bat_status = ReadSmall(battery_ / "status");
            const double uw = ReadNumber(battery_ / "power_now");
            if (uw >= 0) s.bat_w = uw / 1e6;
        }
        ReadCpus(s);
        ReadThreads(s, seconds);
        std::ifstream statm("/proc/self/statm");
        long long pages = 0, rss = 0;
        if (statm >> pages >> rss) s.rss_mb = double(rss) * double(sysconf(_SC_PAGESIZE)) / 1048576;
#else
        (void)seconds;
#endif
        return s;
    }

 private:
#ifdef __linux__
    // /proc/stat's busy and total ticks, all CPUs and each; /proc/cpuinfo's
    // clocks (the kernel measures them as it's read, unlike scaling_cur_freq)
    void ReadCpus(Second& s) {
        std::ifstream stat("/proc/stat");
        std::string line;
        std::vector<std::pair<long long, long long>> now;
        while (std::getline(stat, line) && line.starts_with("cpu")) {
            std::istringstream in(line);
            std::string name;
            long long v[10] = {};
            in >> name;
            for (long long& x : v) in >> x;
            const long long idle = v[3] + v[4];
            long long total = 0;
            for (int i = 0; i < 8; i++) total += v[i];  // guest time is in user's
            now.emplace_back(total - idle, total);
        }
        if (now.size() == cpus_.size() && !now.empty()) {
            auto pct = [&](size_t i) {
                const double total = double(now[i].second - cpus_[i].second);
                return total > 0 ? 100.0 * double(now[i].first - cpus_[i].first) / total : 0.0;
            };
            s.sys_cpu = pct(0);
            s.core_max = 0;
            for (size_t i = 1; i < now.size(); i++) s.core_max = std::max(s.core_max, pct(i));
        }
        cpus_ = std::move(now);
        std::ifstream info("/proc/cpuinfo");
        double sum = 0, most = 0;
        int n = 0;
        while (std::getline(info, line)) {
            if (!line.starts_with("cpu MHz")) continue;
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const double mhz = std::atof(line.c_str() + colon + 1);
            sum += mhz;
            most = std::max(most, mhz);
            n++;
        }
        if (n) {
            s.cpu_mhz_avg = sum / n;
            s.cpu_mhz_max = most;
        }
    }

    // each thread's CPU over the second, from /proc/self/task/*/stat; the
    // process's total and the busiest few by name
    void ReadThreads(Second& s, double seconds) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::map<long, std::pair<std::string, long long>> now;
        for (const auto& e : fs::directory_iterator("/proc/self/task", ec)) {
            const std::string stat = ReadSmall(e.path() / "stat");
            const size_t open = stat.find('('), close = stat.rfind(')');
            if (open == std::string::npos || close == std::string::npos || close < open) continue;
            std::istringstream in(stat.substr(close + 2));
            std::string field;
            long long utime = 0, stime = 0;
            // after the name: state is field 3, utime 14, stime 15
            for (int i = 3; i <= 13 && in >> field; i++) {
            }
            in >> utime >> stime;
            now[std::atol(e.path().filename().string().c_str())] = {
                stat.substr(open + 1, close - open - 1), utime + stime};
        }
        if (!threads_.empty() && seconds > 0) {
            double total = 0;
            std::vector<std::pair<double, std::string>> busy;
            for (const auto& [tid, t] : now) {
                const auto was = threads_.find(tid);
                const long long from = was != threads_.end() ? was->second.second : 0;
                const double pct = 100.0 * double(t.second - from) / ticks_ / seconds;
                total += pct;
                if (pct >= 1) busy.emplace_back(pct, t.first);
            }
            std::sort(busy.begin(), busy.end(), [](auto& a, auto& b) { return a.first > b.first; });
            s.proc_cpu = total;
            for (size_t i = 0; i < busy.size() && i < 5; i++) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%s%s=%.0f", i ? ";" : "",
                              Csv(busy[i].second).c_str(), busy[i].first);
                s.top_threads += buf;
            }
        }
        threads_ = std::move(now);
    }

    std::vector<std::pair<long long, long long>> cpus_;
    std::map<long, std::pair<std::string, long long>> threads_;
    double ticks_ = 100;
#endif
    std::filesystem::path gpu_, hwmon_, battery_;
    double busy_sum_ = 0, busy_max_ = 0, mhz_sum_ = 0, mhz_min_ = 0;
    int busy_n_ = 0, mhz_n_ = 0;
};

class Logger {
 public:
    static Logger& Get() {
        static Logger logger;
        return logger;
    }

    void Start() {
        if (thread_.joinable()) return;
        stopping_ = false;
        thread_ = std::thread([this] { Run(); });
    }

    void Stop() {
        if (!thread_.joinable()) return;
        {
            std::lock_guard lock(wake_mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        thread_.join();
        Close();
    }

 private:
    // false once stopping
    bool SleepFor(std::chrono::milliseconds ms) {
        std::unique_lock lock(wake_mutex_);
        return !wake_.wait_for(lock, ms, [this] { return stopping_; });
    }

    void Run() {
        system_.Find();
        while (true) {
            if (!REXCVAR_GET(perf_log)) {
                if (file_) Close();
                if (!SleepFor(std::chrono::milliseconds(250))) return;
                continue;
            }
            if (!file_ && !Open()) {
                // tried once per turn on
                while (REXCVAR_GET(perf_log))
                    if (!SleepFor(std::chrono::milliseconds(500))) return;
                continue;
            }
            // a line a second, the GPU sampled ten times in it
            const auto due = second_start_ + std::chrono::seconds(1);
            while (Clock::now() < due) {
                system_.Sample();
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                    due - Clock::now());
                if (!SleepFor(std::min(left, std::chrono::milliseconds(100)))) return;
            }
            WriteSecond();
        }
    }

    bool Open() {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path exe;
#ifdef __ANDROID__
        // the process's own is Android's, not band3
        exe = AppFolder() / "band3";
#elif defined(__linux__)
        exe = fs::read_symlink("/proc/self/exe", ec);
#endif
        const fs::path folder = (exe.empty() ? fs::current_path(ec) : exe.parent_path()) / "logs";
        fs::create_directories(folder, ec);
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
        path_ = folder / (std::string("perf-") + stamp + ".csv");
        frames_path_ = folder / (std::string("perf-") + stamp + "-frames.csv");
        file_ = std::fopen(path_.string().c_str(), "w");
        if (!file_) {
            REXLOG_WARN("perf_log: couldn't write {}", path_.string());
            return false;
        }
        WriteContext(tm);
        std::fputs("t_s,clock,screen,in_song,renderer,draw_w,draw_h,display_hz,cap_mode,cap_hz,"
                   "paints,paint_p50,paint_p99,paint_max,paint_hitches,native_paints,shown,"
                   "repeats,skipped,latency_p50,latency_max,game_frames,game_p50,game_p99,"
                   "game_max,game_long,cap_late,cap_wait_ms,frames_drawn,worker_p50,worker_max,"
                   "record_max,gpu_p50,gpu_max,gpu_wait_max,capture_max,publish_p50,publish_max,"
                   "proc_cpu,sys_cpu,core_max,cpu_mhz_avg,cpu_mhz_max,gpu_busy_avg,gpu_busy_max,"
                   "gpu_mhz_avg,gpu_mhz_min,gpu_w,gpu_temp,perf_level,bat_status,bat_w,rss_mb,"
                   "top_threads\n",
                   file_);
        std::fflush(file_);
        start_ = second_start_ = Clock::now();
        // the game's frames are timed from its newest Present before now
        const auto before = render::GamePresentTimes(start_ - std::chrono::seconds(1));
        last_present_ = last_written_present_ = before.empty() ? start_ : before.back();
        cap_ = pacing::GetFrameCapStats();
        prev_events_.clear();
        frames_lines_ = 0;
        // start the callers' notes from now
        {
            std::lock_guard lock(g_mutex);
            g_pending = Pending{};
            g_last_paint_ns = 0;
            g_last_serial = 0;
        }
        g_on.store(true, std::memory_order_relaxed);
        system_.Take(1);  // primes the CPU and thread counters
        REXLOG_INFO("perf_log: writing {}", path_.string());
        return true;
    }

    void Close() {
        g_on.store(false, std::memory_order_relaxed);
        if (file_) {
            std::fclose(file_);
            file_ = nullptr;
            REXLOG_INFO("perf_log: closed {}", path_.string());
        }
        if (frames_) {
            std::fclose(frames_);
            frames_ = nullptr;
        }
    }

    // # lines: what ran, where
    void WriteContext(const std::tm& tm) {
        char when[64];
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
        std::fprintf(file_, "# band3 perf_log %s, build %s\n", when, BuildTag());
#ifdef __linux__
        std::string cmdline = ReadSmall("/proc/self/cmdline");
        std::replace(cmdline.begin(), cmdline.end(), '\0', ' ');
        std::fprintf(file_, "# cmdline: %s\n", cmdline.c_str());
        utsname u{};
        if (uname(&u) == 0) std::fprintf(file_, "# kernel: %s %s\n", u.release, u.machine);
        for (const char* name :
             {"SteamDeck", "SteamGameId", "SteamAppId", "GAMESCOPE_WAYLAND_DISPLAY",
              "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE", "WAYLAND_DISPLAY", "DISPLAY",
              "SDL_VIDEODRIVER", "LD_PRELOAD", "MANGOHUD", "DXVK_FRAME_RATE",
              "ENABLE_GAMESCOPE_WSI", "STEAM_GAMESCOPE_VRR_SUPPORTED"})
            if (const char* v = std::getenv(name)) std::fprintf(file_, "# env %s=%s\n", name, v);
        if (!system_.Gpu().empty()) {
            std::fprintf(file_, "# gpu: %s\n", system_.Gpu().string().c_str());
            std::string sclk = ReadSmall(system_.Gpu() / "pp_dpm_sclk");
            std::replace(sclk.begin(), sclk.end(), '\n', ' ');
            std::fprintf(file_, "# gpu pp_dpm_sclk: %s\n", sclk.c_str());
        }
        std::error_code ec;
        const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
        // the saved settings, which with the command line are what's set
        std::ifstream toml(exe.parent_path() / "band3.toml");
        std::string line;
        while (std::getline(toml, line)) {
            // hidden_characters and the like are long and say nothing here
            if (line.size() > 200) line = line.substr(0, 200) + "...";
            std::fprintf(file_, "# band3.toml: %s\n", line.c_str());
        }
#endif
    }

    void WriteSecond() {
        const auto now = Clock::now();
        const double seconds = std::chrono::duration<double>(now - second_start_).count();
        second_start_ = now;
        Pending p;
        std::string screen;
        {
            std::lock_guard lock(g_mutex);
            p = std::move(g_pending);
            g_pending = Pending{};
            screen = g_screen;
        }
        // the game's Presents in the second, and the time between each
        std::vector<double> game_ms;
        const auto presents = render::GamePresentTimes(now - std::chrono::seconds(3));
        for (const auto& t : presents) {
            if (t <= last_present_) continue;
            if (last_present_.time_since_epoch().count())
                game_ms.push_back(std::chrono::duration<double, std::milli>(t - last_present_).count());
            last_present_ = t;
        }
        const pacing::FrameCapStats cap = pacing::GetFrameCapStats();
        const uint64_t capped = cap.frames - cap_.frames;
        const double cap_wait = capped ? (cap.wait_ms - cap_.wait_ms) / double(capped) : 0;
        const uint64_t cap_late = cap.late - cap_.late;
        cap_ = cap;
        const double display_hz = pacing::DisplayHz();
        const double beat_ms =
            cap.hz > 0 ? 1000 / cap.hz : display_hz > 0 ? 1000 / display_hz : 1000.0 / 60;
        uint64_t game_long = 0;
        for (double ms : game_ms) game_long += ms > 1.5 * beat_ms;
        std::vector<double> sorted_paints = p.paint_ms;
        const double paint_p50 = Rank(sorted_paints, 0.5);
        // only paints a refresh apart can hitch: the emulated GPU's window
        // paints far more often than it swaps
        uint64_t paint_hitches = 0;
        if (paint_p50 > 4)
            for (double ms : p.paint_ms) paint_hitches += ms > 1.5 * paint_p50;

        std::vector<double> worker, record, gpu, wait, capture, publish;
        for (const Frame& f : p.frames) {
            worker.push_back(f.worker_ms);
            record.push_back(f.record_ms);
            wait.push_back(f.wait_ms);
            capture.push_back(f.capture_ms);
            if (f.done && f.submitted && f.done >= f.submitted)
                gpu.push_back(double(f.done - f.submitted) / 1e6);
            if (f.published && f.presented) publish.push_back(double(f.published - f.presented) / 1e6);
        }
        uint32_t w = 0, h = 0;
        render::NativePresentDrawSize(w, h);
        const System::Second sys = system_.Take(seconds);

        const std::time_t tt = std::time(nullptr);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &tt);
#else
        localtime_r(&tt, &tm);
#endif
        char clock[16];
        std::strftime(clock, sizeof(clock), "%H:%M:%S", &tm);
        std::vector<double> lat = p.latency_ms, game = game_ms;
        std::fprintf(
            file_,
            "%.1f,%s,%s,%d,%s,%u,%u,%.2f,%s,%.2f,"
            "%llu,%.2f,%.2f,%.2f,%llu,%llu,%llu,%llu,%llu,%.2f,%.2f,"
            "%zu,%.2f,%.2f,%.2f,%llu,%llu,%.2f,"
            "%zu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"
            "%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.1f,%.0f,%s,%s,%.1f,%.0f,%s\n",
            std::chrono::duration<double>(now - start_).count(), clock, Csv(screen).c_str(),
            render::InSong() ? 1 : 0, render::NativePresenting() ? "native" : "emulated", w, h,
            display_hz, pacing::FrameCapModeName(cap.mode), cap.hz,
            (unsigned long long)p.paints, paint_p50, Rank(sorted_paints, 0.99), Max(p.paint_ms),
            (unsigned long long)paint_hitches, (unsigned long long)p.native_paints,
            (unsigned long long)p.shown, (unsigned long long)p.repeats,
            (unsigned long long)p.skipped, Rank(lat, 0.5), Max(lat),
            game_ms.size(), Rank(game, 0.5), Rank(game, 0.99), Max(game_ms),
            (unsigned long long)game_long, (unsigned long long)cap_late, cap_wait,
            p.frames.size(), Rank(worker, 0.5), Max(worker), Max(record), Rank(gpu, 0.5),
            Max(gpu), Max(wait), Max(capture), Rank(publish, 0.5), Max(publish),
            sys.proc_cpu, sys.sys_cpu, sys.core_max, sys.cpu_mhz_avg, sys.cpu_mhz_max,
            sys.gpu_busy_avg, sys.gpu_busy_max, sys.gpu_mhz_avg, sys.gpu_mhz_min, sys.gpu_w,
            sys.gpu_temp, Csv(sys.perf_level).c_str(), Csv(sys.bat_status).c_str(), sys.bat_w,
            sys.rss_mb, sys.top_threads.c_str());
        std::fflush(file_);

        // the game's Presents join the second's events, for the frames file
        for (size_t i = 0; i < presents.size(); i++) {
            if (presents[i] <= last_written_present_) continue;
            Event e;
            e.type = Event::kGame;
            e.at = std::chrono::duration_cast<std::chrono::nanoseconds>(
                       presents[i].time_since_epoch())
                       .count();
            if (last_written_present_.time_since_epoch().count())
                e.interval_ms = float(
                    std::chrono::duration<double, std::milli>(presents[i] - last_written_present_)
                        .count());
            last_written_present_ = presents[i];
            p.events.push_back(e);
        }
        std::sort(p.events.begin(), p.events.end(),
                  [](const Event& a, const Event& b) { return a.at < b.at; });
        // BAND3_PERF_LOG_ALL_FRAMES=1: every second's, to set heavy frames
        // against the rest
        static const bool all = std::getenv("BAND3_PERF_LOG_ALL_FRAMES") != nullptr;
        const bool bad = all || p.repeats || p.skipped || game_long || paint_hitches;
        if (bad) {
            if (!prev_written_) WriteEvents(prev_events_);
            WriteEvents(p.events);
        }
        prev_written_ = bad;
        prev_events_ = std::move(p.events);
    }

    // about 30 MB at most
    static constexpr uint64_t kMaxFramesLines = 300000;

    void WriteEvents(const std::vector<Event>& events) {
        if (events.empty() || frames_lines_ >= kMaxFramesLines) return;
        if (!frames_) {
            frames_ = std::fopen(frames_path_.string().c_str(), "w");
            if (!frames_) return;
            std::fputs("t_ms,type,frame,kind,interval_ms,latency_ms,repeat,skipped,"
                       "taken_ms,worker_ms,plan_ms,upload_ms,record_ms,submit_ms,gpu_ms,"
                       "wait_ms,publish_ms,capture_ms,draws,cut,decode_ms,pre_ms,walk_ms,passes,"
                       "texture_kb,mesh_kb,textures_first,meshes_first,targets_made,"
                       "arrays_grown,gpu_world,gpu_passes,gpu_post,gpu_overlay\n",
                       frames_);
        }
        static constexpr const char* kKinds[] = {"world", "post", "between", "full"};
        const int64_t start = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                  start_.time_since_epoch())
                                  .count();
        auto ms = [](int64_t from, int64_t to) {
            return from && to ? double(to - from) / 1e6 : -1.0;
        };
        for (const Event& e : events) {
            const double t = double(e.at - start) / 1e6;
            switch (e.type) {
            case Event::kPaint:
                std::fprintf(frames_, "%.3f,paint,%llu,%s,%.2f,%.2f,%d,%u,,,,,,,,,,,,,,,,,,,,,,,,,,\n", t,
                             (unsigned long long)e.serial, e.native ? "native" : "other",
                             e.interval_ms, e.latency_ms, e.repeat ? 1 : 0, e.skipped);
                break;
            case Event::kGame:
                std::fprintf(frames_, "%.3f,game,,,%.2f,,,,,,,,,,,,,,,,,,,,,,,,,,,,,\n", t, e.interval_ms);
                break;
            case Event::kFrame: {
                const Frame& f = e.frame;
                std::fprintf(frames_,
                             "%.3f,frame,%llu,%s,,,,,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,"
                             "%.2f,%.2f,%u,%d,%.2f,%.2f,%.2f,%u,%u,%u,%u,%u,%u,%u,%.2f,%.2f,%.2f,%.2f\n",
                             t, (unsigned long long)f.frame, kKinds[f.kind & 3],
                             ms(f.presented, f.taken), f.worker_ms, f.plan_ms, f.upload_ms,
                             f.record_ms, f.submit_ms, ms(f.submitted, f.done), f.wait_ms,
                             ms(f.presented, f.published), f.capture_ms, f.draws, f.cut ? 1 : 0,
                             f.decode_ms, f.pre_ms, f.walk_ms, f.passes, f.texture_kb,
                             f.mesh_kb, f.textures_first, f.meshes_first, f.targets_made,
                             f.arrays_grown, f.gpu_world, f.gpu_passes, f.gpu_post,
                             f.gpu_overlay);
                break;
            }
            }
            frames_lines_++;
        }
        std::fflush(frames_);
    }

    std::thread thread_;
    std::mutex wake_mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    System system_;
    std::FILE* file_ = nullptr;
    std::FILE* frames_ = nullptr;
    std::filesystem::path path_, frames_path_;
    Clock::time_point start_, second_start_, last_present_, last_written_present_;
    pacing::FrameCapStats cap_;
    std::vector<Event> prev_events_;
    bool prev_written_ = false;
    uint64_t frames_lines_ = 0;
};

// a second's events at most, should the log's thread fall behind
constexpr size_t kMaxEvents = 4096;

}  // namespace

bool On() { return g_on.load(std::memory_order_relaxed); }

void Paint(int64_t now_ns, bool native, uint64_t serial, int64_t presented_ns) {
    if (!On()) return;
    std::lock_guard lock(g_mutex);
    Pending& p = g_pending;
    Event e;
    e.type = Event::kPaint;
    e.at = now_ns;
    e.native = native;
    e.serial = serial;
    p.paints++;
    if (g_last_paint_ns) {
        e.interval_ms = float(double(now_ns - g_last_paint_ns) / 1e6);
        p.paint_ms.push_back(e.interval_ms);
    }
    g_last_paint_ns = now_ns;
    if (native) {
        p.native_paints++;
        if (serial) {
            if (serial == g_last_serial) {
                p.repeats++;
                e.repeat = true;
            } else {
                if (g_last_serial && serial > g_last_serial + 1) {
                    e.skipped = uint32_t(serial - g_last_serial - 1);
                    p.skipped += e.skipped;
                }
                p.shown++;
                if (presented_ns) {
                    e.latency_ms = float(double(now_ns - presented_ns) / 1e6);
                    p.latency_ms.push_back(e.latency_ms);
                }
            }
            g_last_serial = serial;
        }
    } else {
        g_last_serial = 0;
    }
    // the frames file has the native picture's paints only
    if (native && p.events.size() < kMaxEvents) p.events.push_back(e);
}

void FrameDrawn(const Frame& f) {
    if (!On()) return;
    std::lock_guard lock(g_mutex);
    g_pending.frames.push_back(f);
    if (g_pending.events.size() < kMaxEvents) {
        Event e;
        e.type = Event::kFrame;
        e.at = f.published ? f.published : NowNs();
        e.frame = f;
        g_pending.events.push_back(e);
    }
}

void SetScreen(const char* name) {
    std::lock_guard lock(g_mutex);
    g_screen = name ? name : "";
}

void Start() { Logger::Get().Start(); }
void Stop() { Logger::Get().Stop(); }

}  // namespace band3::perf_log
