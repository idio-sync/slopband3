#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The Windows PC's own Wi-Fi network for the wireless Stage Kits (hotspot.h,
// wifi_direct_network.h), apart from Windows: which network adapter is the one
// Wi-Fi Direct made for it, and what went wrong, in words. Pure.

namespace band3::lights::hotspot {

// an IPv4 address in host order (192.168.137.1 is 0xC0A88901) and its prefix
// length
struct Ipv4 {
    uint32_t address = 0;
    int prefix = 0;
};

// one of GetAdaptersAddresses' adapters
struct Adapter {
    std::string description;  // "Microsoft Wi-Fi Direct Virtual Adapter #2"
    bool up = false;
    std::vector<Ipv4> addresses;
};

struct HotspotAddress {
    std::string address;     // "192.168.137.1"
    uint32_t broadcast = 0;  // its network's broadcast address, host order
    // 169.254.x.x: Windows hands out no addresses on it, so a device that
    // joins picks its own (as the Deck's without dnsmasq)
    bool link_local = false;
    bool operator==(const HotspotAddress&) const = default;
};

// The hotspot's address among `adapters`: an up Wi-Fi Direct virtual adapter's
// IPv4 one, Windows' shared network's (192.168.137.x, where Windows hands the
// devices that join addresses) before any other, and link-local ones last.
// nullopt while there's none yet.
std::optional<HotspotAddress> FindHotspotAddress(const std::vector<Adapter>& adapters);

// "192.168.137.1" from host order
std::string FormatIpv4(uint32_t address);

// why the network didn't start, as Windows put it
enum class StartFailure {
    // Wi-Fi Direct isn't there: no Wi-Fi, or a card or driver without it
    kNoWifiDirect,
    // WiFiDirectError::RadioNotAvailable: the Wi-Fi is off
    kRadioOff,
    // WiFiDirectError::ResourceInUse: another Wi-Fi Direct use has it (casting to a screen)
    kInUse,
    // stopped as it started, for no reason Windows gave
    kAborted,
    // still starting after the wait
    kTimedOut,
};
// what's wrong, in words; `detail` is Windows' own message, when it gave one
std::string FailureText(StartFailure failure, std::string_view detail);

}
