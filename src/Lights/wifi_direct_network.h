#pragma once
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include "hotspot_plan.h"
#include "hotspot_windows_plan.h"

// The Windows PC's own Wi-Fi network for the wireless Stage Kits (hotspot.h):
// Wi-Fi Direct's legacy mode (WiFiDirectAdvertisementPublisher with
// LegacySettings), an ordinary WPA2 network any device joins, which needs no
// internet connection to share (Mobile Hotspot does) and no admin. Windows
// gives it an adapter of its own, "Microsoft Wi-Fi Direct Virtual Adapter",
// at 192.168.137.1, and hands the devices that join addresses. The network
// belongs to band3's process, so it goes down with band3, a crash too. Windows
// picks the band; Windows only (elsewhere Start says so). Call from one thread.

namespace band3::lights::hotspot {

class WifiDirectNetwork {
public:
    WifiDirectNetwork();
    // stops it
    ~WifiDirectNetwork();
    WifiDirectNetwork(const WifiDirectNetwork&) = delete;
    WifiDirectNetwork& operator=(const WifiDirectNetwork&) = delete;

    // starts it with `config` and waits for Windows to say it's running, or
    // `cancel`; what's wrong, in words, if it didn't start, else empty
    std::string Start(const Config& config, const std::atomic<bool>& cancel);
    void Stop();
    // false once Windows stopped it (the Wi-Fi turned off, say)
    bool Running() const;
    // the network's name as Windows has it
    std::string Name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// the hotspot's address now (GetAdaptersAddresses' Wi-Fi Direct adapters):
// nullopt while Windows hasn't given it one, and off Windows
std::optional<HotspotAddress> CurrentHotspotAddress();

}
