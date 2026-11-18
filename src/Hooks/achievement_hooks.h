// RB3's achievement writes on rexglue v0.11, as band3's banners
// (src/Game/achievement_banners.h): the SDK's achievement manager unlocks them
// quietly, and band3 posts its own banner in place of the SDK's toast.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <rex/filesystem/xdbf.h>

#include "src/Game/achievement_banners.h"

namespace rex::xam {
class IAchievementManager;
}

namespace band3::achievements {

// the title's achievements and its XDBF data (their pictures), from
// OnTitleLaunch; nulls to let go (shutdown)
void Attach(rex::xam::IAchievementManager* manager, std::unique_ptr<rex::filesystem::IXDBFTitleData> xdbf);

// One XAM message RB3 sends (XMsgInProcessCall, XMsgStartIORequest[Ex]): for
// XGIUserWriteAchievements, unlocks its achievements quietly and posts their
// banners before the SDK answers it. Any guest thread.
void BeforeMessage(uint32_t app, uint32_t message, uint32_t buffer, uint32_t length, uint8_t* base);

// an achievement's name and description; nullopt for one the title doesn't have
std::optional<AchievementText> Find(uint32_t id);
// its picture as PNG bytes: the file an achievements.toml names, else the
// game's own (its XDBF image, as v0.10's icon cache read); nullopt for none
std::optional<std::vector<uint8_t>> IconPng(uint32_t id);

}  // namespace band3::achievements
