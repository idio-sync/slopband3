// Checks the Windows hotspot's plan (src/Lights/hotspot_windows_plan.cpp):
// which adapter is the one Wi-Fi Direct made for it and its address there,
// and what went wrong, in words.

#include <doctest/doctest.h>
#include "src/Lights/hotspot_windows_plan.h"

using namespace band3::lights::hotspot;

namespace {

// a.b.c.d in host order
uint32_t Ip(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return a << 24 | b << 16 | c << 8 | d; }

Adapter WifiDirect(std::vector<Ipv4> addresses, bool up = true) {
    return {.description = "Microsoft Wi-Fi Direct Virtual Adapter #2", .up = up,
            .addresses = std::move(addresses)};
}

}

TEST_CASE("the hotspot's address is its Wi-Fi Direct adapter's, Windows' shared network first") {
    const Adapter ethernet{.description = "Intel(R) Ethernet Connection", .up = true,
                           .addresses = {{Ip(192, 168, 50, 20), 24}}};
    const Adapter wifi{.description = "Intel(R) Wi-Fi 6 AX201 160MHz", .up = true,
                       .addresses = {{Ip(10, 0, 0, 5), 24}}};

    SUBCASE("none until Windows gives it one") {
        CHECK_FALSE(FindHotspotAddress({}).has_value());
        CHECK_FALSE(FindHotspotAddress({ethernet, wifi}).has_value());
        CHECK_FALSE(FindHotspotAddress({WifiDirect({})}).has_value());
        CHECK_FALSE(FindHotspotAddress({WifiDirect({{Ip(192, 168, 137, 1), 24}}, false)}).has_value());
    }
    SUBCASE("as seen on a Realtek 8832CU (2026-10-25): 192.168.137.1/24") {
        const auto found = FindHotspotAddress({ethernet, WifiDirect({{Ip(192, 168, 137, 1), 24}}), wifi});
        REQUIRE(found);
        CHECK(found->address == "192.168.137.1");
        CHECK(found->broadcast == Ip(192, 168, 137, 255));
        CHECK_FALSE(found->link_local);
    }
    SUBCASE("the shared network wins over another Wi-Fi Direct adapter's, link-local loses") {
        const Adapter casting = WifiDirect({{Ip(169, 254, 7, 9), 16}});
        Adapter other = WifiDirect({{Ip(172, 20, 1, 1), 16}});
        other.description = "Microsoft Wi-Fi Direct Virtual Adapter #1";
        const auto found = FindHotspotAddress({casting, other, WifiDirect({{Ip(192, 168, 137, 1), 24}})});
        REQUIRE(found);
        CHECK(found->address == "192.168.137.1");
        const auto without = FindHotspotAddress({casting, other});
        REQUIRE(without);
        CHECK(without->address == "172.20.1.1");
        CHECK(without->broadcast == Ip(172, 20, 255, 255));
    }
    SUBCASE("only link-local: Windows hands out no addresses") {
        const auto found = FindHotspotAddress({WifiDirect({{Ip(169, 254, 7, 9), 16}})});
        REQUIRE(found);
        CHECK(found->link_local);
        CHECK(found->broadcast == Ip(169, 254, 255, 255));
    }
}

TEST_CASE("addresses read as dotted quads") {
    CHECK(FormatIpv4(Ip(192, 168, 137, 1)) == "192.168.137.1");
    CHECK(FormatIpv4(0) == "0.0.0.0");
    CHECK(FormatIpv4(0xFFFFFFFF) == "255.255.255.255");
}

TEST_CASE("what went wrong reads as a sentence, with Windows' words where it gave some") {
    CHECK(FailureText(StartFailure::kRadioOff, {}).find("Wi-Fi is off") != std::string::npos);
    CHECK(FailureText(StartFailure::kInUse, {}).find("casting") != std::string::npos);
    CHECK(FailureText(StartFailure::kAborted, {}) == "The hotspot didn't start: Windows stopped it.");
    CHECK(FailureText(StartFailure::kAborted, "Access is denied") ==
          "The hotspot didn't start: Windows stopped it: Access is denied.");
    CHECK(FailureText(StartFailure::kNoWifiDirect, "Class not registered").ends_with(": Class not registered."));
    for (const auto f : {StartFailure::kNoWifiDirect, StartFailure::kRadioOff, StartFailure::kInUse,
                         StartFailure::kAborted, StartFailure::kTimedOut}) {
        CHECK(FailureText(f, {}).ends_with("."));
    }
}
