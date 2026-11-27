#include "overshell_pc_menu.h"
#include <algorithm>
#include <atomic>

namespace band3::overshell {

namespace {

constexpr std::string_view kLeave = "overshell_leave";
constexpr std::string_view kOvershellPrefix = "overshell_";
// band3's own entries (PC Menu, LAN Play), which aren't the overshell's
constexpr std::string_view kBand3Prefix = "overshell_band3_";

std::atomic<bool> g_requested{false};

}  // namespace

bool IsOvershellOptions(std::string_view list_name, std::span<const std::string_view> entries) {
    if (list_name != kOptionsList) return false;
    return std::ranges::any_of(entries, [](std::string_view entry) {
        return entry.starts_with(kOvershellPrefix) && !entry.starts_with(kBand3Prefix);
    });
}

std::optional<size_t> PcMenuIndex(std::span<const std::string_view> entries) {
    if (std::ranges::find(entries, kPcMenu) != entries.end()) return std::nullopt;
    const auto leave = std::ranges::find(entries, kLeave);
    return static_cast<size_t>(leave - entries.begin());
}

const char* FallbackName(std::string_view token) {
    return token == kPcMenu ? kPcMenuLabel : nullptr;
}

int OptionsRows(int scene_rows, bool in_track_mode) {
    return in_track_mode ? scene_rows : std::min(scene_rows, kMenuOptionsRows);
}

void RequestPcMenu() { g_requested = true; }

bool PcMenuRequested() { return g_requested.exchange(false); }

}  // namespace band3::overshell
