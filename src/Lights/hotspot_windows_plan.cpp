#include "hotspot_windows_plan.h"

namespace band3::lights::hotspot {

namespace {

constexpr uint32_t kSharedNetwork = 0xC0A88900;  // 192.168.137.0/24
constexpr uint32_t kLinkLocal = 0xA9FE0000;      // 169.254.0.0/16

bool InNetwork(uint32_t address, uint32_t network, int prefix) {
    const uint32_t mask = prefix <= 0 ? 0 : 0xFFFFFFFFu << (32 - prefix);
    return (address & mask) == network;
}

// lower is better
int Rank(uint32_t address) {
    if (InNetwork(address, kSharedNetwork, 24)) return 0;
    if (InNetwork(address, kLinkLocal, 16)) return 2;
    return 1;
}

}

std::string FormatIpv4(uint32_t address) {
    return std::to_string(address >> 24) + "." + std::to_string((address >> 16) & 0xFF) + "." +
           std::to_string((address >> 8) & 0xFF) + "." + std::to_string(address & 0xFF);
}

std::optional<HotspotAddress> FindHotspotAddress(const std::vector<Adapter>& adapters) {
    std::optional<Ipv4> best;
    for (const Adapter& adapter : adapters) {
        if (!adapter.up || adapter.description.find("Wi-Fi Direct") == std::string::npos) continue;
        for (const Ipv4& ip : adapter.addresses) {
            if (ip.address == 0 || ip.prefix <= 0 || ip.prefix > 32) continue;
            if (!best || Rank(ip.address) < Rank(best->address)) best = ip;
        }
    }
    if (!best) return std::nullopt;
    const uint32_t host_bits = best->prefix == 32 ? 0 : 0xFFFFFFFFu >> best->prefix;
    return HotspotAddress{.address = FormatIpv4(best->address),
                          .broadcast = best->address | host_bits,
                          .link_local = Rank(best->address) == 2};
}

std::string FailureText(StartFailure failure, std::string_view detail) {
    std::string out;
    switch (failure) {
    case StartFailure::kNoWifiDirect:
        out = "This PC's Wi-Fi can't run a network of its own (it needs Wi-Fi Direct, which "
              "casting to a wireless display also uses)";
        break;
    case StartFailure::kRadioOff:
        return "The Wi-Fi is off, or this PC has none. Turn it on (airplane mode off) for the hotspot.";
    case StartFailure::kInUse:
        return "The Wi-Fi is busy with another Wi-Fi Direct connection (casting to a screen, say). "
               "End that, then turn Wi-Fi hotspot off and on.";
    case StartFailure::kAborted: out = "The hotspot didn't start: Windows stopped it"; break;
    case StartFailure::kTimedOut: return "The hotspot didn't start: Windows didn't say it was running.";
    }
    if (!detail.empty()) out += ": " + std::string(detail);
    return out + ".";
}

}
