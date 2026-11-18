// band3's banners for RB3's achievements on rexglue v0.11, in place of the
// SDK's own toast, as on main (v0.10's achievement notification dialog).
//
// RB3 writes its achievements through XGI's XGIUserWriteAchievements (XAM app
// 0xFB, message 0xB0008). band3 sees the message first (achievement_hooks.cpp):
// it unlocks each with the SDK's achievement manager quietly (kSuppress: saved,
// no toast), posts a banner for each newly unlocked (src/notices.h), then lets
// the SDK answer the message, which finds them unlocked and shows nothing.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "src/notices.h"

namespace band3::achievements {

// an achievement's text from the game's data
struct AchievementText {
  std::string label;
  std::string description;
};

enum class Unlock { kNew, kAlready, kUnknown };

// Unlocks each of `ids` in order with `unlock`; the banners for those newly
// unlocked, named as `find` says (or by number).
std::vector<notices::Notice> UnlockNotices(std::span<const uint32_t> ids,
                                           const std::function<Unlock(uint32_t)>& unlock,
                                           const std::function<std::optional<AchievementText>(uint32_t)>& find);

}  // namespace band3::achievements
