#include "src/Game/achievement_banners.h"

#include <format>

namespace band3::achievements {

std::vector<notices::Notice> UnlockNotices(std::span<const uint32_t> ids,
                                           const std::function<Unlock(uint32_t)>& unlock,
                                           const std::function<std::optional<AchievementText>(uint32_t)>& find) {
  std::vector<notices::Notice> out;
  for (const uint32_t id : ids) {
    if (unlock(id) != Unlock::kNew) continue;
    const std::optional<AchievementText> text = find ? find(id) : std::nullopt;
    out.push_back(notices::Notice{
        .key = std::format("achievement {}", id),
        .title = "Achievement unlocked",
        .line = text && !text->label.empty() ? text->label : std::format("Achievement {}", id),
        .detail = text ? text->description : std::string(),
        .highlight = true,
        .achievement = id,
    });
  }
  return out;
}

}  // namespace band3::achievements
