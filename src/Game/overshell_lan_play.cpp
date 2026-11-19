#include "overshell_lan_play.h"
#include <algorithm>
#include <atomic>

namespace band3::overshell_lan_play {

namespace {

// Play Online, and Online Options in its place once online, by each token
// Deluxe picks between (pc_text.h)
constexpr std::string_view kBelow[] = {
    "overshell_register_online", "go_overshell_register_online", "live_overshell_register_online",
    "overshell_online_options",  "go_overshell_online_options",  "live_overshell_online_options",
};

std::atomic<bool> g_requested{false};

}  // namespace

std::optional<size_t> LanPlayIndex(std::span<const std::string_view> entries, bool lan_running) {
    if (!lan_running) return std::nullopt;
    if (std::ranges::find(entries, kLanPlay) != entries.end()) return std::nullopt;
    const auto online = std::ranges::find_if(
        entries, [](std::string_view entry) { return std::ranges::find(kBelow, entry) != std::end(kBelow); });
    if (online == entries.end()) return std::nullopt;
    return static_cast<size_t>(online - entries.begin()) + 1;
}

const char* FallbackName(std::string_view token) { return token == kLanPlay ? kLanPlayLabel : nullptr; }

void RequestLanPlay() { g_requested = true; }

bool LanPlayRequested() { return g_requested.exchange(false); }

}  // namespace band3::overshell_lan_play
