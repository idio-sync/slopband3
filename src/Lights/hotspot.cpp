#include "hotspot.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#endif
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include "hotspot_plan.h"
#include "wifi_direct_network.h"
#include "src/Video/child_process.h"
#include "src/settings.h"
#include "src/steam_deck.h"

namespace band3::lights::hotspot {

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// a change waits this long for the next before it's applied, so a name typed
// a letter at a time starts the hotspot once
constexpr auto kSettle = 1s;
// how often a running hotspot is checked on
constexpr auto kCheckInterval = 5s;

struct Shared {
    std::mutex mutex;
    std::condition_variable cv;
    bool stop = false;
    // what the settings ask for (Follow), from the UI thread: nullopt is off
    std::optional<Config> wanted;
    Clock::time_point wanted_since{};
    Status status;
    std::thread thread;
    // ends an nmcli that's running, at Stop
    std::atomic<bool> cancel{false};
};
Shared g;
std::mutex g_lifecycle_mutex;
bool g_started = false;

struct Ran {
    bool ok = false;
    int exit_code = -1;
    std::vector<std::string> lines;
    // nmcli itself couldn't be run
    bool missing = false;
};

Ran Nmcli(const std::vector<std::string>& args) {
    Ran ran;
    const video::ProcessResult result = video::RunProcess(
        "nmcli", args, [&](std::string_view line) { ran.lines.emplace_back(line); }, &g.cancel);
    ran.missing = !result.started;
    ran.exit_code = result.exit_code;
    ran.ok = result.started && !result.cancelled && result.exit_code == 0;
    if (ran.missing) REXLOG_WARN("Hotspot: nmcli couldn't be run: {}", result.error);
    return ran;
}

void SetStatus(Status status) {
    std::lock_guard<std::mutex> lock(g.mutex);
    g.status = std::move(status);
}

Status Problem(std::string text) {
    REXLOG_WARN("Hotspot: {}", text);
    return {.state = Status::State::kProblem, .problem = std::move(text)};
}

bool HasDnsmasq() {
    std::error_code error;
    for (const std::string_view path : kDnsmasqPaths) {
        if (std::filesystem::exists(path, error)) return true;
    }
    return false;
}

constexpr std::string_view kNoNmcli =
    "This system has no NetworkManager (nmcli), so band3 can't run a hotspot.";

class Runner {
public:
    void Run() {
        std::optional<Config> applied;
        bool acted = false;
        for (;;) {
            std::optional<Config> wanted;
            Clock::time_point since;
            {
                std::unique_lock<std::mutex> lock(g.mutex);
                g.cv.wait_for(lock, 250ms, [] { return g.stop; });
                if (g.stop) break;
                wanted = g.wanted;
                since = g.wanted_since;
            }
            const auto now = Clock::now();
            // the first time at once: a hotspot a band3 that crashed left up
            // goes down with the setting off
            if (!acted || (wanted != applied && now - since >= kSettle)) {
                Apply(wanted, !acted);
                applied = wanted;
                acted = true;
            }
            if (up_ && now >= next_check_) Check(now);
        }
        g.cancel = false;
        if (maybe_up_) Down();
    }

private:
    void Apply(const std::optional<Config>& wanted, bool first) {
        if (!wanted) {
            if (maybe_up_ || (first && Active())) Down();
            SetStatus({});
            return;
        }
        if (const std::string problem = ConfigProblem(*wanted); !problem.empty()) {
            if (maybe_up_) Down();
            SetStatus({.state = Status::State::kProblem, .problem = problem});
            return;
        }
        SetStatus({.state = Status::State::kStarting, .name = wanted->name});
        const Ran devices = Nmcli(DevicesArgs());
        if (devices.missing) return SetStatus(Problem(std::string(kNoNmcli)));
        const auto device = FindWifiDevice(devices.lines);
        if (!device) return SetStatus(Problem("This Deck's Wi-Fi wasn't found."));
        if (!device->available) {
            return SetStatus(Problem("The Wi-Fi is off. Turn it on (airplane mode off) for the hotspot."));
        }
        const Addressing addressing = HasDnsmasq() ? Addressing::kDhcp : Addressing::kLinkLocal;
        Ran made = Nmcli(ModifyArgs(*wanted, addressing));
        if (!made.ok && made.exit_code == kNotFound) {
            made = Nmcli(AddArgs(*wanted, device->name, addressing));
        }
        if (!made.ok) {
            return SetStatus(Problem("NetworkManager wouldn't make the hotspot: " + ErrorText(made.lines)));
        }
        REXLOG_INFO("Hotspot: starting {} on {}", wanted->name, device->name);
        maybe_up_ = true;
        const Ran started = Nmcli(UpArgs(device->name));
        if (!started.ok) {
            if (g.cancel) return;
            up_ = false;
            return SetStatus(Problem("The hotspot didn't start: " + ErrorText(started.lines)));
        }
        const std::string address = FirstAddress(Nmcli(AddressArgs(device->name)).lines);
        REXLOG_INFO("Hotspot: {} is up, this Deck at {} ({})", wanted->name, address,
                    addressing == Addressing::kDhcp ? "DHCP" : "link-local, no dnsmasq");
        up_ = true;
        next_check_ = Clock::now() + kCheckInterval;
        SetStatus({.state = Status::State::kOn,
                   .name = wanted->name,
                   .password = wanted->password,
                   .address = address,
                   .link_local = addressing == Addressing::kLinkLocal});
    }

    // a running hotspot that stopped (Wi-Fi joined another network, or turned
    // off) isn't started again until the settings change: that could take the
    // Wi-Fi back from a network the player picked
    void Check(Clock::time_point now) {
        next_check_ = now + kCheckInterval;
        const Ran active = Nmcli(ActiveArgs());
        if (!active.ok || ListsConnection(active.lines)) return;
        up_ = false;
        maybe_up_ = false;
        SetStatus(Problem("The hotspot stopped: the Wi-Fi joined another network, or was turned off. "
                          "Turn Wi-Fi hotspot off, then on, to start it again."));
    }

    bool Active() {
        const Ran active = Nmcli(ActiveArgs());
        return active.ok && ListsConnection(active.lines);
    }

    void Down() {
        REXLOG_INFO("Hotspot: stopping it");
        Nmcli(DownArgs());
        up_ = false;
        maybe_up_ = false;
    }

    // band3 started the hotspot and it's running
    bool up_ = false;
    // band3 asked for it to start, so it may be running: Stop takes it down
    bool maybe_up_ = false;
    Clock::time_point next_check_{};
};

#ifdef _WIN32
// how often the address is looked up until Windows gives it one
constexpr auto kAddressWait = 1s;
// times in a row Windows may stop it before band3 stops starting it again
constexpr int kMaxRestarts = 3;
// running this long, a stop isn't counted with the ones before it
constexpr auto kSteady = 60s;

// Windows' Wi-Fi Direct network (wifi_direct_network.h): nothing outlives
// band3, so there's nothing a crash left up to take down at the start
class WindowsRunner {
public:
    void Run() {
        std::optional<Config> applied;
        bool acted = false;
        for (;;) {
            std::optional<Config> wanted;
            Clock::time_point since;
            {
                std::unique_lock<std::mutex> lock(g.mutex);
                g.cv.wait_for(lock, 250ms, [] { return g.stop; });
                if (g.stop) break;
                wanted = g.wanted;
                since = g.wanted_since;
            }
            const auto now = Clock::now();
            if (!acted || (wanted != applied && now - since >= kSettle)) {
                Apply(wanted);
                applied = wanted;
                acted = true;
            }
            if (network_ && Clock::now() >= next_check_) Check(Clock::now());
        }
        g.cancel = false;
        network_.reset();
    }

private:
    void Apply(const std::optional<Config>& wanted) {
        if (network_) REXLOG_INFO("Hotspot: stopping it");
        network_.reset();
        restarts_ = 0;
        if (!wanted) return SetStatus({});
        if (const std::string problem = ConfigProblem(*wanted); !problem.empty()) {
            return SetStatus({.state = Status::State::kProblem, .problem = problem});
        }
        config_ = *wanted;
        StartNetwork();
    }

    void StartNetwork() {
        SetStatus({.state = Status::State::kStarting, .name = config_.name});
        auto network = std::make_unique<WifiDirectNetwork>();
        if (const std::string problem = network->Start(config_, g.cancel); !problem.empty() || g.cancel) {
            if (!g.cancel) SetStatus(Problem(problem));
            return;
        }
        network_ = std::move(network);
        name_ = network_->Name();
        if (name_.empty()) name_ = config_.name;
        address_.reset();
        started_ = Clock::now();
        next_check_ = started_;
        REXLOG_INFO("Hotspot: {} is up (Wi-Fi Direct)", name_);
        SetStatus(On());
    }

    void Check(Clock::time_point now) {
        next_check_ = now + (address_ ? kCheckInterval : kAddressWait);
        if (!network_->Running()) {
            network_.reset();
            if (now - started_ >= kSteady) restarts_ = 0;
            if (++restarts_ > kMaxRestarts) {
                return SetStatus(Problem("The hotspot stopped, and didn't start again. Turn Wi-Fi hotspot "
                                         "off, then on, to try again."));
            }
            REXLOG_WARN("Hotspot: Windows stopped it; starting it again");
            return StartNetwork();
        }
        const auto address = CurrentHotspotAddress();
        if (address == address_) return;
        address_ = address;
        if (address_) {
            REXLOG_INFO("Hotspot: this PC at {} on {}{}", address_->address, name_,
                        address_->link_local ? " (link-local: Windows hands out no addresses)" : "");
        }
        SetStatus(On());
    }

    Status On() const {
        Status status{.state = Status::State::kOn, .name = name_, .password = config_.password};
        if (address_) {
            status.address = address_->address;
            status.link_local = address_->link_local;
            status.broadcast = htonl(address_->broadcast);
        }
        return status;
    }

    Config config_;
    std::unique_ptr<WifiDirectNetwork> network_;
    std::string name_;
    std::optional<HotspotAddress> address_;
    Clock::time_point started_{};
    Clock::time_point next_check_{};
    int restarts_ = 0;
};
#endif

}

void Follow() {
    std::optional<Config> wanted;
    if (REXCVAR_GET(wifi_hotspot)) {
        wanted = Config{REXCVAR_GET(wifi_hotspot_name), REXCVAR_GET(wifi_hotspot_password)};
    }
    std::lock_guard<std::mutex> lock(g.mutex);
    if (wanted == g.wanted) return;
    g.wanted = std::move(wanted);
    g.wanted_since = Clock::now();
}

void Start() {
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (g_started) return;
    // a test harness run leaves the Wi-Fi alone
    if (REXCVAR_GET(test_port) != 0) return;
#ifdef _WIN32
    // through Proton on a Deck there's no Wi-Fi Direct
    if (steam_deck::IsSteamDeck()) return;
#else
    if (!steam_deck::IsSteamDeck()) return;
#endif
    g_started = true;
    Follow();
    {
        std::lock_guard<std::mutex> shared(g.mutex);
        g.stop = false;
    }
    g.cancel = false;
#ifdef _WIN32
    g.thread = std::thread([] { WindowsRunner().Run(); });
#else
    g.thread = std::thread([] { Runner().Run(); });
#endif
}

void Stop() {
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (!g_started) return;
    {
        std::lock_guard<std::mutex> shared(g.mutex);
        g.stop = true;
    }
    g.cancel = true;
    g.cv.notify_one();
    if (g.thread.joinable()) g.thread.join();
    SetStatus({});
    g_started = false;
}

Status Current() {
    std::lock_guard<std::mutex> lock(g.mutex);
    return g.status;
}

}
