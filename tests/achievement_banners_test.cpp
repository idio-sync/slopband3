// Checks the banners band3 shows for the achievements RB3 writes
// (src/Game/achievement_banners.h): one for each newly unlocked, none for one
// already unlocked or unknown, with its name and description as main showed.

#include <doctest/doctest.h>

#include <map>
#include <vector>

#include "src/Game/achievement_banners.h"

using band3::achievements::AchievementText;
using band3::achievements::UnlockNotices;
using band3::achievements::Unlock;

namespace {

std::optional<AchievementText> Find(uint32_t id) {
  if (id == 25) return AchievementText{.label = "Got Gold", .description = "Earned a gold star."};
  if (id == 26) return AchievementText{.label = "", .description = ""};
  return std::nullopt;
}

}  // namespace

TEST_CASE("a newly unlocked achievement is a highlighted banner with its name") {
  const std::vector<uint32_t> ids{25};
  const auto notices = UnlockNotices(ids, [](uint32_t) { return Unlock::kNew; }, Find);
  REQUIRE(notices.size() == 1);
  CHECK(notices[0].key == "achievement 25");
  CHECK(notices[0].title == "Achievement unlocked");
  CHECK(notices[0].line == "Got Gold");
  CHECK(notices[0].detail == "Earned a gold star.");
  CHECK(notices[0].highlight);
  CHECK(notices[0].achievement == 25u);
}

TEST_CASE("an achievement already unlocked or unknown shows no banner") {
  const std::vector<uint32_t> ids{25, 99};
  std::map<uint32_t, Unlock> results{{25, Unlock::kAlready}, {99, Unlock::kUnknown}};
  const auto notices = UnlockNotices(ids, [&](uint32_t id) { return results[id]; }, Find);
  CHECK(notices.empty());
}

TEST_CASE("every achievement written is unlocked, in order") {
  const std::vector<uint32_t> ids{26, 25, 25};
  std::vector<uint32_t> unlocked;
  std::map<uint32_t, int> seen;
  const auto notices = UnlockNotices(
      ids,
      [&](uint32_t id) {
        unlocked.push_back(id);
        return seen[id]++ ? Unlock::kAlready : Unlock::kNew;
      },
      Find);
  CHECK(unlocked == std::vector<uint32_t>{26, 25, 25});
  REQUIRE(notices.size() == 2);
  // no name in the game's data: its number
  CHECK(notices[0].line == "Achievement 26");
  CHECK(notices[0].detail.empty());
  CHECK(notices[1].line == "Got Gold");
}
