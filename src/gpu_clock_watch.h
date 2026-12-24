#pragma once
#include <charconv>
#include <optional>
#include <string_view>
#include <utility>

// Warns when the GPU runs below the manual clock set for it. Steam's Manual
// GPU Clock (Quick Access > Performance) puts amdgpu in manual mode and sets
// the GPU's lowest and highest clock to the slider's value. On 2026-12-05 the
// limits read 1600-1600 MHz (pp_dpm_sclk "0: 1600Mhz 1: 200Mhz * 2: 1600Mhz")
// while the GPU ran at 200 MHz for two whole sessions, 100% busy, 50-58 ms a
// frame: the Deck had been through five suspends, and a reboot cleared it.
// Nothing in the game could tell, so it read as band3 running badly.
//
// On Linux a thread reads amdgpu's sysfs four times a second: the performance
// level, the manual lowest clock (pp_od_clk_voltage's OD_SCLK), the clock
// (hwmon freq1_input) and the load (gpu_busy_percent). Five busy seconds below
// three quarters of the lowest clock log a warning and show a banner; two at
// it again log and show that it's back. Elsewhere it does nothing.
// BAND3_GPU_CLOCK_WATCH_DEVICE=<folder> reads that folder instead of the GPU's
// sysfs device (the same files, and hwmon/<name>/freq1_input), for a test.
//
// The same thread holds the GPU at the gpu_clock setting. On 2026-12-23
// Steam's slider said 1600 MHz, but the GPU stayed in automatic for the whole
// session: as the game started Steam asked for the clock and amdgpu refused it
// ("pp_od_clk_voltage is not accessible if power_dpm_force_performance_level
// is not in manual mode"). band3 asks SteamOS's manager (steamos-manager, over
// D-Bus, which needs no root) for manual mode first and the clock second,
// then reads sysfs to see that both took. ClockKeeper decides when.

namespace band3::gpu_clock_watch {

// pp_od_clk_voltage's OD_SCLK lines, the lowest and highest clock in MHz:
//   OD_SCLK:
//   0:        200Mhz
//   1:       1600Mhz
inline std::optional<std::pair<int, int>> ParseOdSclk(std::string_view text) {
    const size_t start = text.find("OD_SCLK:");
    if (start == std::string_view::npos) return std::nullopt;
    text.remove_prefix(start + 8);
    int mhz[2] = {-1, -1};
    for (int i = 0; i < 2; i++) {
        const size_t nl = text.find('\n');
        if (nl == std::string_view::npos) return std::nullopt;
        text.remove_prefix(nl + 1);
        const size_t colon = text.find(':');
        if (colon == std::string_view::npos || text.substr(0, colon) != std::string_view(i ? "1" : "0"))
            return std::nullopt;
        std::string_view rest = text.substr(colon + 1);
        while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
        const auto r = std::from_chars(rest.data(), rest.data() + rest.size(), mhz[i]);
        if (r.ec != std::errc() || std::string_view(r.ptr, rest.data() + rest.size()).substr(0, 3) != "Mhz")
            return std::nullopt;
    }
    return std::pair{mhz[0], mhz[1]};
}

// one look at the GPU
struct Sample {
    bool manual = false;  // power_dpm_force_performance_level is "manual"
    int min_mhz = -1;     // OD_SCLK's lowest clock; -1 unknown
    double mhz = -1;      // the clock now; -1 unknown
    double busy = -1;     // percent; -1 unknown
};

// Fed a sample at a time, says when the GPU got stuck below its manual lowest
// clock and when it came back. A stuck sample is a busy one (half the time or
// more) below three quarters of the lowest clock; an idle one says nothing,
// the clock may drop with no work. A lowest clock of 300 MHz or less is the
// slider at its bottom: what was asked for.
class Detector {
 public:
    enum class Event { kNone, kStuck, kBack };

    explicit Detector(int stuck_samples = 20, int back_samples = 8)
        : stuck_samples_(stuck_samples), back_samples_(back_samples) {}

    Event Add(const Sample& s) {
        const bool watched = s.manual && s.min_mhz > 300 && s.mhz > 0;
        const bool slow = watched && s.busy >= 50 && s.mhz < 0.75 * s.min_mhz;
        const bool fine = !watched || s.mhz >= 0.9 * s.min_mhz;
        if (!stuck_) {
            if (slow) {
                if (++slow_ >= stuck_samples_) {
                    stuck_ = true;
                    fine_ = 0;
                    stuck_min_ = s.min_mhz;
                    return Event::kStuck;
                }
            } else if (fine) {
                slow_ = 0;
            }
        } else {
            if (fine) {
                if (++fine_ >= back_samples_) {
                    stuck_ = false;
                    slow_ = 0;
                    return Event::kBack;
                }
            } else if (slow) {
                fine_ = 0;
            }
        }
        return Event::kNone;
    }

    bool Stuck() const { return stuck_; }
    // the lowest clock it was stuck below
    int StuckMin() const { return stuck_min_; }

 private:
    int stuck_samples_, back_samples_;
    int slow_ = 0, fine_ = 0, stuck_min_ = -1;
    bool stuck_ = false;
};

// Holds the GPU at a clock: fed a look at the GPU once a second, says when to
// ask for the clock, when to say it can't be had and when to put back what was
// there. Steam sets its own clock as games and its menus open and close, so a
// clock that's lost is asked for again.
class ClockKeeper {
 public:
    enum class Action {
        kNone,
        kApply,    // ask for manual mode and the clock
        kHeld,     // it took: log it
        kFailed,   // it was asked for kTries times and never took: tell the player
        kRestore,  // the setting was turned off: put back what was there
    };
    static constexpr int kTries = 3;
    // looks between tries after that
    static constexpr int kRetryLooks = 30;

    // `want_mhz`: the setting, 0 to leave the clock alone. `s`: as it is now
    Action Look(int want_mhz, const Sample& s) {
        if (want_mhz != want_) {
            want_ = want_mhz;
            tries_ = 0;
            wait_ = 0;
            held_ = false;
            failed_ = false;
        }
        if (want_ <= 0) {
            if (!applied_) return Action::kNone;
            applied_ = false;
            return Action::kRestore;
        }
        if (s.manual && s.min_mhz == want_) {
            tries_ = 0;
            wait_ = 0;
            failed_ = false;
            if (held_) return Action::kNone;
            held_ = true;
            return Action::kHeld;
        }
        held_ = false;
        if (wait_ > 0) {
            wait_--;
            return Action::kNone;
        }
        if (tries_ >= kTries) {
            wait_ = kRetryLooks;
            tries_ = kTries - 1;  // one more try after the wait
            if (failed_) return Action::kNone;
            failed_ = true;
            return Action::kFailed;
        }
        tries_++;
        applied_ = true;
        return Action::kApply;
    }

 private:
    int want_ = 0;
    int tries_ = 0, wait_ = 0;
    bool held_ = false, failed_ = false;
    bool applied_ = false;  // band3 changed the GPU, so there's something to put back
};

// at startup, after the settings load; Stop at shutdown
void Start();
void Stop();

}  // namespace band3::gpu_clock_watch
