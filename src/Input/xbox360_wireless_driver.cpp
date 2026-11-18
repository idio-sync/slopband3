#include "xbox360_wireless_driver.h"
#include <memory>

#ifdef __linux__
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <rex/logging/logger.h>
#include "xbox360_wireless.h"
#include "xinput_state.h"

extern char** environ;
#endif

namespace band3::input {

#ifndef __linux__

std::unique_ptr<rex::input::InputDriver> CreateXbox360WirelessDriver() { return nullptr; }
std::vector<PadSample> Xbox360WirelessSamples() { return {}; }
bool IsXbox360Wireless(uint64_t) { return false; }
bool PowerOffXbox360Wireless(uint64_t) { return false; }

#else

namespace {

using rex::X_RESULT;
using rex::X_STATUS;
using rex::input::DeviceId;
using rex::input::DeviceInfo;

constexpr uint64_t kDeviceIdBase = 0x4233585700000000ull;  // "B3XW"
constexpr const char* kGuidPrefix = "band3-x360w:";
constexpr int kChannels = 4;
// the adapters xpad knows as Xbox 360 wireless receivers
constexpr std::pair<uint16_t, uint16_t> kAdapters[] = {
    {0x045e, 0x0719}, {0x045e, 0x0291}, {0x045e, 0x02a9}};
// a controller that hasn't said which it is by then is taken for a gamepad
constexpr auto kAnnounceWait = std::chrono::milliseconds(1000);
constexpr auto kScanInterval = std::chrono::seconds(2);
// the watcher's environment variable: "<band3's pid> <device node>"
constexpr const char* kWatcherVar = "BAND3_X360W_GIVE_BACK";

std::atomic<uint64_t> g_generation{0};

// Gives the adapter's channels that have no driver back to the kernel's
// (xpad), as band3 does when it lets go of them.
void GiveBack(int fd) {
    for (int channel = 0; channel < kChannels; channel++) {
        usbdevfs_getdriver driver{};
        driver.interface = channel * 2;
        // ENODATA: no driver, so band3's to give back
        if (ioctl(fd, USBDEVFS_GETDRIVER, &driver) == 0) continue;
        usbdevfs_ioctl command{channel * 2, USBDEVFS_CONNECT, nullptr};
        ioctl(fd, USBDEVFS_IOCTL, &command);
    }
}

// The watcher: band3 started again with kWatcherVar set, before main, so
// nothing else of band3 starts. It waits for band3 to end, however it ends,
// and gives the adapter back.
__attribute__((constructor)) void WatchForGiveBack() {
    const char* job = std::getenv(kWatcherVar);
    if (!job) return;
    // not "band3", so what looks for band3 by name doesn't find the watcher
    prctl(PR_SET_NAME, "band3-x360w", 0, 0, 0);
    int pid = 0;
    char node[256] = {};
    if (std::sscanf(job, "%d %255s", &pid, node) != 2) _exit(1);
    const int pidfd = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
    if (pidfd >= 0) {
        pollfd waiting{pidfd, POLLIN, 0};
        while (poll(&waiting, 1, -1) < 0 && errno == EINTR) {
        }
    } else {
        while (kill(pid, 0) == 0) usleep(200 * 1000);
    }
    const int fd = open(node, O_RDWR | O_CLOEXEC);
    if (fd >= 0) {
        GiveBack(fd);
        close(fd);
    }
    _exit(0);
}

// starts the watcher for the adapter at `node`
void StartWatcher(const std::string& node) {
    char self[4096];
    const ssize_t length = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (length <= 0) return;
    self[length] = '\0';
    // band3's environment, without Steam's overlay
    std::vector<std::string> env;
    for (char** e = environ; e && *e; e++) {
        if (std::strncmp(*e, "LD_PRELOAD=", 11) == 0) continue;
        if (std::strncmp(*e, kWatcherVar, std::strlen(kWatcherVar)) == 0) continue;
        env.emplace_back(*e);
    }
    env.push_back(std::string(kWatcherVar) + "=" + std::to_string(getpid()) + " " + node);
    std::vector<char*> envp;
    for (auto& e : env) envp.push_back(e.data());
    envp.push_back(nullptr);
    char name[] = "band3-x360w (gives the Xbox 360 wireless adapter back as band3 ends)";
    char* argv[] = {name, nullptr};
    pid_t watcher = 0;
    if (posix_spawn(&watcher, self, nullptr, nullptr, argv, envp.data()) != 0) {
        REXLOG_WARN("Xbox 360 wireless: couldn't start the watcher that gives the adapter back "
                    "if band3 ends suddenly");
    }
}

std::optional<std::string> ReadLine(const std::string& path) {
    std::ifstream file(path);
    std::string line;
    if (!file || !std::getline(file, line)) return std::nullopt;
    return line;
}

// the adapters plugged in, as their device nodes
std::vector<std::string> FindAdapters() {
    std::vector<std::string> out;
    DIR* dir = opendir("/sys/bus/usb/devices");
    if (!dir) return out;
    while (dirent* entry = readdir(dir)) {
        const std::string base = std::string("/sys/bus/usb/devices/") + entry->d_name;
        const auto vendor = ReadLine(base + "/idVendor");
        const auto product = ReadLine(base + "/idProduct");
        const auto bus = ReadLine(base + "/busnum");
        const auto dev = ReadLine(base + "/devnum");
        if (!vendor || !product || !bus || !dev) continue;
        const auto v = static_cast<uint16_t>(std::strtoul(vendor->c_str(), nullptr, 16));
        const auto p = static_cast<uint16_t>(std::strtoul(product->c_str(), nullptr, 16));
        bool known = false;
        for (const auto& [kv, kp] : kAdapters) known = known || (v == kv && p == kp);
        if (!known) continue;
        char node[64];
        std::snprintf(node, sizeof(node), "/dev/bus/usb/%03d/%03d", std::atoi(bus->c_str()),
                      std::atoi(dev->c_str()));
        out.push_back(node);
    }
    closedir(dir);
    return out;
}

struct Controller {
    DeviceId id{};
    // band3 lists it once it's said which it is, or once it's had kAnnounceWait to
    bool listed = false;
    std::chrono::steady_clock::time_point connected_at;
    uint8_t subtype = 0;
    uint32_t serial = 0;
    Gamepad360 state;
    uint32_t packet_number = 0;
};

struct Channel {
    int number = 0;
    bool claimed = false;
    usbdevfs_urb in_urb{};
    uint8_t in_buffer[32] = {};
    usbdevfs_urb out_urb{};
    uint8_t out_buffer[12] = {};
    bool out_busy = false;
    std::deque<w360::Command> out_queue;
    std::optional<w360::Command> rumble;
    std::optional<Controller> controller;
};

class Adapter {
public:
    explicit Adapter(std::string node) : node_(std::move(node)) {}

    // takes its channels from xpad; false if it can't have any
    bool Open() {
        fd_ = open(node_.c_str(), O_RDWR | O_CLOEXEC);
        if (fd_ < 0) {
            error_ = std::strerror(errno);
            return false;
        }
        for (int n = 0; n < kChannels; n++) {
            Channel& channel = channels_[n];
            channel.number = n;
            usbdevfs_disconnect_claim claim{};
            claim.interface = n * 2;
            claim.flags = USBDEVFS_DISCONNECT_CLAIM_EXCEPT_DRIVER;
            std::strcpy(claim.driver, "usbfs");
            if (ioctl(fd_, USBDEVFS_DISCONNECT_CLAIM, &claim) < 0) {
                error_ = std::strerror(errno);
                continue;
            }
            channel.claimed = true;
        }
        if (std::none_of(std::begin(channels_), std::end(channels_),
                         [](const Channel& c) { return c.claimed; })) {
            close(fd_);
            fd_ = -1;
            return false;
        }
        StartWatcher(node_);
        for (Channel& channel : channels_) {
            if (!channel.claimed) continue;
            SubmitIn(channel);
            Send(channel, w360::Inquiry());
        }
        return true;
    }

    const std::string& node() const { return node_; }
    const std::string& error() const { return error_; }
    bool gone() const { return gone_; }

    // reads what came in, sends what's waiting; false once it's unplugged
    bool Pump(std::mutex& mutex, int timeout_ms) {
        pollfd waiting{fd_, POLLOUT, 0};
        poll(&waiting, 1, timeout_ms);
        std::lock_guard<std::mutex> lock(mutex);
        for (;;) {
            usbdevfs_urb* done = nullptr;
            if (ioctl(fd_, USBDEVFS_REAPURBNDELAY, &done) < 0) {
                if (errno == ENODEV) gone_ = true;
                break;
            }
            Completed(*done);
        }
        const auto now = std::chrono::steady_clock::now();
        for (Channel& channel : channels_) {
            if (channel.controller && !channel.controller->listed &&
                now - channel.controller->connected_at >= kAnnounceWait) {
                channel.controller->listed = true;
                REXLOG_INFO("Xbox 360 wireless: a controller on channel {} didn't say which it "
                            "is; it plays as a gamepad",
                            channel.number + 1);
            }
            Flush(channel);
        }
        return !gone_;
    }

    // with the driver's mutex held
    Channel* Find(DeviceId id) {
        for (Channel& channel : channels_) {
            if (channel.controller && channel.controller->listed && channel.controller->id == id) {
                return &channel;
            }
        }
        return nullptr;
    }
    std::array<Channel, kChannels>& channels() { return channels_; }

    void Rumble(Channel& channel, uint8_t strong, uint8_t weak) {
        channel.rumble = w360::Rumble(strong, weak);
        Flush(channel);
    }

    // the controller goes away once it's off, as when its own guide button
    // turns it off: the channel says so (kPresence)
    void PowerOff(Channel& channel) {
        channel.rumble.reset();
        Send(channel, w360::PowerOff());
    }

    // gives the channels back to xpad
    void Close() {
        if (fd_ < 0) return;
        for (Channel& channel : channels_) {
            if (!channel.claimed) continue;
            ioctl(fd_, USBDEVFS_DISCARDURB, &channel.in_urb);
            if (channel.out_busy) ioctl(fd_, USBDEVFS_DISCARDURB, &channel.out_urb);
        }
        for (int i = 0; i < 2 * kChannels; i++) {
            usbdevfs_urb* done = nullptr;
            if (ioctl(fd_, USBDEVFS_REAPURBNDELAY, &done) < 0) break;
        }
        for (Channel& channel : channels_) {
            if (!channel.claimed) continue;
            unsigned int interface = channel.number * 2;
            ioctl(fd_, USBDEVFS_RELEASEINTERFACE, &interface);
            channel.claimed = false;
        }
        if (!gone_) GiveBack(fd_);
        close(fd_);
        fd_ = -1;
    }

private:
    void SubmitIn(Channel& channel) {
        channel.in_urb = {};
        channel.in_urb.type = USBDEVFS_URB_TYPE_INTERRUPT;
        channel.in_urb.endpoint = static_cast<unsigned char>(0x81 + channel.number * 2);
        channel.in_urb.buffer = channel.in_buffer;
        channel.in_urb.buffer_length = sizeof(channel.in_buffer);
        channel.in_urb.usercontext = &channel;
        if (ioctl(fd_, USBDEVFS_SUBMITURB, &channel.in_urb) < 0 && errno == ENODEV) gone_ = true;
    }

    void Send(Channel& channel, const w360::Command& command) {
        channel.out_queue.push_back(command);
        Flush(channel);
    }

    // sends the next command if none is on its way; a rumble waits its turn,
    // and only the latest is sent
    void Flush(Channel& channel) {
        if (channel.out_busy || !channel.claimed) return;
        w360::Command command;
        if (!channel.out_queue.empty()) {
            command = channel.out_queue.front();
            channel.out_queue.pop_front();
        } else if (channel.rumble) {
            command = *channel.rumble;
            channel.rumble.reset();
        } else {
            return;
        }
        std::memcpy(channel.out_buffer, command.data(), command.size());
        channel.out_urb = {};
        channel.out_urb.type = USBDEVFS_URB_TYPE_INTERRUPT;
        channel.out_urb.endpoint = static_cast<unsigned char>(0x01 + channel.number * 2);
        channel.out_urb.buffer = channel.out_buffer;
        channel.out_urb.buffer_length = sizeof(channel.out_buffer);
        channel.out_urb.usercontext = &channel;
        if (ioctl(fd_, USBDEVFS_SUBMITURB, &channel.out_urb) == 0) {
            channel.out_busy = true;
        } else if (errno == ENODEV) {
            gone_ = true;
        }
    }

    void Completed(usbdevfs_urb& urb) {
        Channel& channel = *static_cast<Channel*>(urb.usercontext);
        if (&urb == &channel.out_urb) {
            channel.out_busy = false;
            if (urb.status == -ENODEV || urb.status == -ESHUTDOWN) gone_ = true;
            return;
        }
        if (urb.status == -ENODEV || urb.status == -ESHUTDOWN) {
            gone_ = true;
            return;
        }
        if (urb.status == 0) {
            Received(channel, w360::Parse({channel.in_buffer, static_cast<size_t>(urb.actual_length)}));
        }
        SubmitIn(channel);
    }

    void Received(Channel& channel, const w360::Packet& packet) {
        switch (packet.kind) {
        case w360::PacketKind::kPresence:
            if (packet.connected && !channel.controller) {
                Connected(channel);
            } else if (!packet.connected && channel.controller) {
                if (channel.controller->listed) {
                    REXLOG_INFO("Xbox 360 wireless: {} on channel {} went away",
                                w360::NameFor(channel.controller->subtype), channel.number + 1);
                }
                channel.controller.reset();
            }
            break;
        case w360::PacketKind::kAnnouncement:
            if (!channel.controller) Connected(channel);
            if (!channel.controller->listed || channel.controller->subtype != packet.subtype) {
                channel.controller->subtype = packet.subtype;
                channel.controller->serial = packet.serial;
                channel.controller->listed = true;
                REXLOG_INFO("Xbox 360 wireless: {} on channel {} (type {})",
                            w360::NameFor(packet.subtype), channel.number + 1, packet.subtype);
            }
            break;
        case w360::PacketKind::kInput:
            if (!channel.controller) Connected(channel);
            if (!(packet.state == channel.controller->state)) {
                channel.controller->state = packet.state;
                channel.controller->packet_number++;
            }
            break;
        case w360::PacketKind::kOther:
            break;
        }
    }

    void Connected(Channel& channel) {
        Controller controller;
        controller.id = static_cast<DeviceId>(kDeviceIdBase + ++g_generation);
        controller.connected_at = std::chrono::steady_clock::now();
        channel.controller = controller;
        // the ring light shows the channel, as xpad's does
        Send(channel, w360::Light(channel.number + 1));
    }

    const std::string node_;
    int fd_ = -1;
    bool gone_ = false;
    std::string error_;
    std::array<Channel, kChannels> channels_;
};

class Xbox360WirelessDriver;
std::mutex g_running_mutex;
Xbox360WirelessDriver* g_running = nullptr;

class Xbox360WirelessDriver final : public rex::input::InputDriver {
public:
    Xbox360WirelessDriver() : InputDriver(nullptr, 0) {}
    ~Xbox360WirelessDriver() override { Stop(); }

    X_STATUS Setup() override {
        // the adapters there now, before SDL looks for gamepads, so it never
        // opens their controllers through xpad
        Scan();
        thread_ = std::thread([this] { Run(); });
        std::lock_guard<std::mutex> lock(g_running_mutex);
        g_running = this;
        return X_STATUS_SUCCESS;
    }

    void EnumerateDevices(std::vector<DeviceInfo>& out) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& adapter : adapters_) {
            for (const Channel& channel : adapter->channels()) {
                const auto& c = channel.controller;
                if (!c || !c->listed) continue;
                DeviceInfo info;
                info.id = c->id;
                info.name = w360::NameFor(c->subtype);
                char guid[64];
                // by its serial number, so it's the same controller next time
                // (left_out_controllers)
                std::snprintf(guid, sizeof(guid), "%s%08x", kGuidPrefix, c->serial);
                info.guid = guid;
                info.subtype = w360::CapsFor(c->subtype).sub_type;
                out.push_back(std::move(info));
            }
        }
    }

    X_RESULT GetDeviceState(DeviceId id, rex::input::X_INPUT_STATE* out_state) override {
        std::lock_guard<std::mutex> lock(mutex_);
        Channel* channel = Find(id);
        if (!channel) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (out_state) {
            out_state->packet_number = channel->controller->packet_number;
            StoreGamepad(channel->controller->state, out_state->gamepad);
        }
        return X_ERROR_SUCCESS;
    }

    X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t,
                                   rex::input::X_INPUT_CAPABILITIES* out_caps) override {
        std::lock_guard<std::mutex> lock(mutex_);
        Channel* channel = Find(id);
        if (!channel) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (out_caps) StoreCaps(w360::CapsFor(channel->controller->subtype), *out_caps);
        return X_ERROR_SUCCESS;
    }

    X_RESULT SetDeviceVibration(DeviceId id, rex::input::X_INPUT_VIBRATION* vibration) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& adapter : adapters_) {
            Channel* channel = adapter->Find(id);
            if (!channel) continue;
            if (vibration && channel->controller->subtype == kSubtypeGamepad) {
                const uint16_t strong = vibration->left_motor_speed;
                const uint16_t weak = vibration->right_motor_speed;
                adapter->Rumble(*channel, static_cast<uint8_t>(strong >> 8),
                                static_cast<uint8_t>(weak >> 8));
            }
            return X_ERROR_SUCCESS;
        }
        return X_ERROR_DEVICE_NOT_CONNECTED;
    }

    X_RESULT GetDeviceKeystroke(DeviceId id, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return Find(id) ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    bool Has(DeviceId id) {
        std::lock_guard<std::mutex> lock(mutex_);
        return Find(id) != nullptr;
    }

    bool PowerOff(DeviceId id) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& adapter : adapters_) {
            Channel* channel = adapter->Find(id);
            if (!channel) continue;
            REXLOG_INFO("Xbox 360 wireless: turning off the {} on channel {}",
                        w360::NameFor(channel->controller->subtype), channel->number + 1);
            adapter->PowerOff(*channel);
            return true;
        }
        return false;
    }

    std::vector<PadSample> Samples() {
        std::vector<PadSample> out;
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& adapter : adapters_) {
            for (const Channel& channel : adapter->channels()) {
                const auto& c = channel.controller;
                if (!c || !c->listed) continue;
                PadSample sample;
                // out of SDL's instance ids' way
                sample.id = 0x40000000u | static_cast<uint32_t>(static_cast<uint64_t>(c->id) & 0xFFFFFF);
                sample.vendor = 0x045e;
                sample.product = 0x02a1;
                sample.buttons = SdlButtons(c->state.buttons);
                out.push_back(sample);
            }
        }
        return out;
    }

private:
    // XInput's buttons as SDL_GamepadButton bits, as the matcher reads SDL's
    static uint32_t SdlButtons(uint16_t b) {
        using namespace xbox;
        constexpr std::pair<uint16_t, int> kMap[] = {
            {kButtonA, 0},       {kButtonB, 1},        {kButtonX, 2},        {kButtonY, 3},
            {kBack, 4},          {kStart, 6},          {kLeftThumb, 7},      {kRightThumb, 8},
            {kLeftShoulder, 9},  {kRightShoulder, 10}, {kDpadUp, 11},        {kDpadDown, 12},
            {kDpadLeft, 13},     {kDpadRight, 14}};
        uint32_t out = 0;
        for (const auto& [bit, sdl] : kMap) {
            if (b & bit) out |= 1u << sdl;
        }
        return out;
    }

    // with mutex_ held
    Channel* Find(DeviceId id) {
        for (const auto& adapter : adapters_) {
            if (Channel* channel = adapter->Find(id)) return channel;
        }
        return nullptr;
    }

    void Run() {
        auto next_scan = std::chrono::steady_clock::now() + kScanInterval;
        while (!stop_) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= next_scan) {
                next_scan = now + kScanInterval;
                Scan();
            }
            std::vector<Adapter*> open;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& adapter : adapters_) open.push_back(adapter.get());
            }
            if (open.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            // each adapter waits its share of a few milliseconds for something
            for (Adapter* adapter : open) adapter->Pump(mutex_, 4 / static_cast<int>(open.size()));
            std::lock_guard<std::mutex> lock(mutex_);
            std::erase_if(adapters_, [](const std::unique_ptr<Adapter>& adapter) {
                if (!adapter->gone()) return false;
                REXLOG_INFO("Xbox 360 wireless: adapter {} unplugged", adapter->node());
                adapter->Close();
                return true;
            });
        }
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& adapter : adapters_) adapter->Close();
        adapters_.clear();
    }

    void Scan() {
        for (const std::string& node : FindAdapters()) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                const bool open = std::any_of(adapters_.begin(), adapters_.end(),
                                              [&](const auto& a) { return a->node() == node; });
                if (open) continue;
            }
            auto adapter = std::make_unique<Adapter>(node);
            if (!adapter->Open()) {
                if (failed_.insert(node).second) {
                    REXLOG_WARN("Xbox 360 wireless: can't read the adapter at {} ({}); xpad keeps "
                                "it, and its controllers play as gamepads",
                                node, adapter->error());
                }
                continue;
            }
            failed_.erase(node);
            REXLOG_INFO("Xbox 360 wireless: reading the adapter at {} (xpad gets it back when "
                        "band3 ends)",
                        node);
            std::lock_guard<std::mutex> lock(mutex_);
            adapters_.push_back(std::move(adapter));
        }
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(g_running_mutex);
            if (g_running == this) g_running = nullptr;
        }
        stop_ = true;
        if (thread_.joinable()) thread_.join();
    }

    std::atomic<bool> stop_{false};
    std::thread thread_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Adapter>> adapters_;
    // the Run thread's
    std::set<std::string> failed_;
};

}

std::unique_ptr<rex::input::InputDriver> CreateXbox360WirelessDriver() {
    return std::make_unique<Xbox360WirelessDriver>();
}

std::vector<PadSample> Xbox360WirelessSamples() {
    std::lock_guard<std::mutex> lock(g_running_mutex);
    return g_running ? g_running->Samples() : std::vector<PadSample>{};
}

bool IsXbox360Wireless(uint64_t id) {
    std::lock_guard<std::mutex> lock(g_running_mutex);
    return g_running && g_running->Has(static_cast<DeviceId>(id));
}

bool PowerOffXbox360Wireless(uint64_t id) {
    std::lock_guard<std::mutex> lock(g_running_mutex);
    return g_running && g_running->PowerOff(static_cast<DeviceId>(id));
}

#endif

}
