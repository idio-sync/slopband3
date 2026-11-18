#include "achievement_hooks.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

#include <rex/filesystem/xdbf.h>
#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/title.h>
#include <rex/types.h>
#include <rex/xam/achievement_manager.h>

#include "generated/band3_init.h"
#include "src/notices.h"
#include "src/sdk_export.h"

namespace band3::achievements {

namespace {

std::atomic<rex::xam::IAchievementManager*> g_manager{nullptr};
// the title's XDBF data, for the pictures (UI thread reads, set at launch)
std::mutex g_xdbf_mutex;
std::unique_ptr<rex::filesystem::IXDBFTitleData> g_xdbf;

// XGI, XAM's app for achievements, and its XGIUserWriteAchievements: a count
// and the entries ({user index, achievement id}, 8 bytes each)
constexpr uint32_t kXgiApp = 0xFB;
constexpr uint32_t kWriteAchievements = 0x000B0008;
constexpr uint32_t kEntrySize = 8;
// as the SDK's handler: more is a bad message, which it refuses
constexpr uint32_t kMaxAchievements = 1000;

Unlock QuietUnlock(rex::xam::IAchievementManager& manager, uint32_t id) {
  // saved, without the SDK's toast: band3's banner shows it
  switch (manager.UnlockAchievement(id, rex::xam::AchievementNotification::kSuppress)) {
    case rex::xam::AchievementUnlockResult::kUnlocked: return Unlock::kNew;
    case rex::xam::AchievementUnlockResult::kAlreadyUnlocked: return Unlock::kAlready;
    case rex::xam::AchievementUnlockResult::kUnknownAchievement: return Unlock::kUnknown;
  }
  return Unlock::kUnknown;
}

std::optional<rex::Achievement> Lookup(uint32_t id) {
  rex::xam::IAchievementManager* manager = g_manager.load();
  if (!manager) return std::nullopt;
  for (rex::Achievement& a : manager->ListAchievements()) {
    if (a.id == id) return std::move(a);
  }
  return std::nullopt;
}

}  // namespace

void Attach(rex::xam::IAchievementManager* manager, std::unique_ptr<rex::filesystem::IXDBFTitleData> xdbf) {
  g_manager.store(manager);
  std::lock_guard lock(g_xdbf_mutex);
  g_xdbf = std::move(xdbf);
}

void BeforeMessage(uint32_t app, uint32_t message, uint32_t buffer, uint32_t length, uint8_t* base) {
  if (app != kXgiApp || message != kWriteAchievements || !buffer || length < 8) return;
  rex::xam::IAchievementManager* manager = g_manager.load();
  if (!manager) return;
  const uint32_t count = REX_LOAD_U32(buffer);
  const uint32_t entries = REX_LOAD_U32(buffer + 4);
  if (!entries || count == 0 || count > kMaxAchievements) return;
  std::vector<uint32_t> ids;
  ids.reserve(count);
  for (uint32_t i = 0; i < count; i++) ids.push_back(REX_LOAD_U32(entries + i * kEntrySize + 4));
  for (notices::Notice& notice : UnlockNotices(ids, [manager](uint32_t id) { return QuietUnlock(*manager, id); }, Find)) {
    REXLOG_INFO("Achievement unlocked: {} ({})", notice.line, *notice.achievement);
    notices::Post(std::move(notice));
  }
}

std::optional<AchievementText> Find(uint32_t id) {
  const std::optional<rex::Achievement> a = Lookup(id);
  if (!a) return std::nullopt;
  return AchievementText{.label = a->label, .description = a->description};
}

std::optional<std::vector<uint8_t>> IconPng(uint32_t id) {
  const std::optional<rex::Achievement> a = Lookup(id);
  if (!a) return std::nullopt;
  if (!a->icon_path.empty()) {
    std::ifstream in(std::filesystem::path(a->icon_path), std::ios::binary);
    if (in) return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  std::lock_guard lock(g_xdbf_mutex);
  if (!g_xdbf || !g_xdbf->IsValid() || !a->image_id) return std::nullopt;
  const rex::filesystem::XDBFBlock image = g_xdbf->GetEntry(rex::filesystem::XDBFSection::kImage, a->image_id);
  if (!image || !image.size) return std::nullopt;
  return std::vector<uint8_t>(image.buffer, image.buffer + image.size);
}

}  // namespace band3::achievements

// XMsgStartIORequest(app, message, overlapped, buffer, length) and its Ex
// (one more argument): how RB3 sends XGI's messages. The SDK answers them
// after band3 has looked.
extern "C" REX_FUNC(__imp__XMsgStartIORequest) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XMsgStartIORequest");
  band3::achievements::BeforeMessage(ctx.r3.u32, ctx.r4.u32, ctx.r6.u32, ctx.r7.u32, base);
  if (sdk) {
    sdk(ctx, base);
  } else {
    ctx.r3.u64 = 0x80004005;  // E_FAIL
  }
}

extern "C" REX_FUNC(__imp__XMsgStartIORequestEx) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XMsgStartIORequestEx");
  band3::achievements::BeforeMessage(ctx.r3.u32, ctx.r4.u32, ctx.r6.u32, ctx.r7.u32, base);
  if (sdk) {
    sdk(ctx, base);
  } else {
    ctx.r3.u64 = 0x80004005;  // E_FAIL
  }
}
