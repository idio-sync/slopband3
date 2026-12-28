// game:\ on rexglue v0.11: the game's file calls with a game:\ path, sent where
// src/Content/game_overlay_paths.h routes them (see src/game_writes.h). v0.11
// mounts the game data read-only and can't layer the writes folder over it, so
// these rewrite the path the game passes before the SDK's own call sees it:
//   - to the writes folder's mount (band3::kWritesDevice) for what the writes
//     folder has, or what the game changes (a read-only layer's file copied up first);
//   - to a content import layer's mount (band3::kImportDevicePrefix N) for what
//     the first layer that has it holds;
//   - to the game data's mount, spelled as the SDK reads it, for a Latin-1 or
//     `.`-segment path (a custom song's Latin-1 e-acute, Deluxe's `game:.\`);
//   - for a directory more than one folder has, to band3's listing of them all
//     (MergedDirectory), opened here and handed to the game through the SDK's
//     object table.
// The rewritten name goes in a guest block of the calling thread's; the
// caller's own attributes are left as they were.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <rex/filesystem/file_system.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/types/io.h>
#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/string/text.h>

#include "generated/band3_init.h"
#include "src/Content/game_overlay_paths.h"
#include "src/Content/merged_directory.h"
#include "src/game_writes.h"
#include "src/sdk_compat/kernel.h"
#include "src/sdk_export.h"

namespace {

namespace fs = rex::filesystem;
using band3::GameOverlay;
using band3::content::OpenIntent;
using band3::content::Presence;
using band3::content::Route;
using rex::kernel::X_ANSI_STRING;
using rex::kernel::X_OBJECT_ATTRIBUTES;

// NtCreateFile's 9th argument (CreateOptions), on the caller's stack
constexpr uint32_t kNinthArgument = 0x54;
// what opening for any of these changes a file
constexpr uint32_t kWriteAccess = 0x40000000 /* GENERIC_WRITE */ | 0x10000000 /* GENERIC_ALL */ |
                                  0x2 /* FILE_WRITE_DATA */ | 0x4 /* FILE_APPEND_DATA */;
constexpr uint32_t kFileDirectoryFile = 0x1;
constexpr uint32_t kFileSynchronousIo = 0x10 | 0x20;
constexpr uint32_t kFileOpened = 1;
// FILE_SUPERSEDE 0, FILE_OPEN 1, FILE_CREATE 2, FILE_OPEN_IF 3, FILE_OVERWRITE 4, FILE_OVERWRITE_IF 5
constexpr uint32_t kFileOpen = 1;

// a guest block of the calling thread's, for the rewritten attributes and name
constexpr uint32_t kScratchSize = 2048;
// the attributes (0xC), then the name's ANSI_STRING (8), then its characters
constexpr uint32_t kNameOffset = 0xC;
constexpr uint32_t kCharsOffset = 0x14;

uint32_t Scratch() {
  thread_local uint32_t block = 0;
  if (!block) {
    if (rex::kernel::ISystemHeap* heap = band3::sdk::SystemHeap()) block = heap->SystemHeapAlloc(kScratchSize);
  }
  return block;
}

std::mutex g_copy_mutex;

OpenIntent IntentFor(uint32_t access, uint32_t disposition, uint32_t options) {
  OpenIntent intent;
  intent.write = (access & kWriteAccess) != 0;
  intent.create = disposition == 0 || disposition == 2 || disposition == 3 || disposition == 5;
  intent.keep_contents = disposition == 1 || disposition == 2 || disposition == 3;
  intent.directory = (options & kFileDirectoryFile) != 0;
  return intent;
}

// The root a DOS-style name (game:\...) comes with: the console's CreateFile
// passes the DOS devices directory's pseudo handle, -3, as the root
constexpr uint32_t kDosDevicesRoot = 0xFFFFFFFD;

bool NoRoot(uint32_t root) { return root == 0 || root == kDosDevicesRoot; }

// the name in guest object attributes; empty for one relative to a directory
// handle (left to the SDK) or without a name
std::string GuestName(uint8_t* base, uint32_t attributes_ptr) {
  if (!attributes_ptr) return {};
  const auto* attributes = reinterpret_cast<const X_OBJECT_ATTRIBUTES*>(base + attributes_ptr);
  if (!NoRoot(attributes->root_directory) || !attributes->name_ptr) return {};
  const auto* name = reinterpret_cast<const X_ANSI_STRING*>(base + uint32_t(attributes->name_ptr));
  const uint32_t chars = name->pointer;
  const uint16_t length = name->length;
  if (!chars || !length) return {};
  return std::string(reinterpret_cast<const char*>(base + chars), length);
}

// writes `path` as an ANSI_STRING at block + kNameOffset; false if it won't fit
bool StoreName(uint8_t* base, uint32_t block, const std::string& path) {
  if (!block || path.size() + kCharsOffset > kScratchSize) return false;
  auto* name = reinterpret_cast<X_ANSI_STRING*>(base + block + kNameOffset);
  std::memcpy(base + block + kCharsOffset, path.data(), path.size());
  name->length = uint16_t(path.size());
  name->maximum_length = uint16_t(path.size());
  name->pointer = block + kCharsOffset;
  return true;
}

// object attributes like those at attributes_ptr, naming `path`; 0 if they won't fit
uint32_t AttributesFor(uint8_t* base, uint32_t attributes_ptr, const std::string& path) {
  const uint32_t block = Scratch();
  if (!StoreName(base, block, path)) return 0;
  auto* attributes = reinterpret_cast<X_OBJECT_ATTRIBUTES*>(base + block);
  attributes->root_directory = 0;
  attributes->name_ptr = block + kNameOffset;
  attributes->attributes =
      uint32_t(reinterpret_cast<const X_OBJECT_ATTRIBUTES*>(base + attributes_ptr)->attributes);
  return block;
}

std::string Join(std::string_view device, const std::string& relative) {
  std::string path(device);
  if (!relative.empty()) path += '\\' + relative;
  return path;
}

// a name the SDK reads as written: ASCII, `\` between parts, no `.` parts
bool Plain(const std::string& name, const std::string& relative) {
  for (const char c : name) {
    if (static_cast<unsigned char>(c) >= 0x80 || c == '/') return false;
  }
  const std::string tail = relative.empty() ? std::string() : "\\" + relative;
  if (name.size() < tail.size() || name.compare(name.size() - tail.size(), tail.size(), tail) != 0) {
    return false;
  }
  const std::string head = name.substr(0, name.size() - tail.size());
  return head.find('.') == std::string::npos && (head.empty() || head.back() != '\\');
}

// read-only layer `layer`'s file at `relative` (an import layer's or the game
// data's) copied to the writes folder, unless it's there already
bool CopyUp(const GameOverlay& overlay, size_t layer, const std::string& relative) {
  std::lock_guard lock(g_copy_mutex);
  if (band3::content::PresenceIn(overlay.writes, relative) == Presence::kFile) return true;
  const auto from = band3::content::HostPathIn(overlay.layers.read_only[layer], relative);
  const auto to = band3::content::HostPathIn(overlay.writes, relative);
  std::error_code ec;
  std::filesystem::create_directories(to.parent_path(), ec);
  // under a temporary name first: a copy cut short (a crash, a full disk)
  // would otherwise be taken as the copied file from then on
  auto partial = to;
  partial += L".band3-copying";
  std::filesystem::copy_file(from, partial, std::filesystem::copy_options::overwrite_existing, ec);
  if (!ec) std::filesystem::rename(partial, to, ec);
  if (ec) {
    std::error_code ignored;
    std::filesystem::remove(partial, ignored);
    REXLOG_ERROR("game:\\{} stays read-only: can't copy it to {} ({})", relative,
                 rex::string::PathToUTF8(to), ec.message());
    return false;
  }
  REXLOG_INFO("game:\\{}: the game changes it, so it's copied from {} to {}", relative,
              rex::string::PathToUTF8(overlay.layers.read_only[layer]), rex::string::PathToUTF8(to));
  return true;
}

// the folders the writes folder needs for `relative`
void MakeParents(const GameOverlay& overlay, const std::string& relative) {
  std::error_code ec;
  std::filesystem::create_directories(band3::content::HostPathIn(overlay.writes, relative).parent_path(), ec);
}

// Where a game:\ open of `name` goes, with what it needs done first; nullopt
// to leave the call as it is. `merged` for a directory more than one folder
// has (or one the game data hides a folder of): band3's listing of them all.
std::optional<std::string> Target(const GameOverlay& overlay, const std::string& name,
                                  const OpenIntent& intent, std::string& relative, bool& merged) {
  merged = false;
  const auto rel = band3::content::GameRelativePath(name, overlay.game_device);
  if (!rel) return std::nullopt;
  relative = *rel;
  const Presence writes = band3::content::PresenceIn(overlay.writes, relative);
  const band3::content::ReadOnlyFind found = band3::content::FindReadOnly(overlay.layers, relative);
  const size_t data_layer = overlay.layers.read_only.size() - 1;
  switch (band3::content::RouteOpen(intent, writes, found.presence)) {
    case Route::kData:
      if (found.presence == Presence::kDirectory &&
          (found.directories > 1 || !band3::content::HiddenChildren(overlay.layers, relative).empty())) {
        merged = true;
        return Join(overlay.LayerDevice(found.layer), relative);
      }
      // an import layer's, or (nothing there) the game data's, as the SDK reads it
      if (found.presence != Presence::kNone && found.layer != data_layer) {
        return Join(overlay.LayerDevice(found.layer), relative);
      }
      // a folder the game data hides (an import layer kept in it) isn't game:\'s:
      // asked of the writes folder, which hasn't it either
      if (found.presence == Presence::kNone &&
          band3::content::PresenceIn(overlay.data, relative) != Presence::kNone) {
        return Join(band3::kWritesDevice, relative);
      }
      if (Plain(name, relative)) return std::nullopt;
      return Join(overlay.game_device, relative);
    case Route::kMerged:
      merged = true;
      return Join(band3::kWritesDevice, relative);
    case Route::kCopyUpThenWrites:
      if (!CopyUp(overlay, found.layer, relative)) return std::nullopt;
      return Join(band3::kWritesDevice, relative);
    case Route::kParentsThenWrites:
      MakeParents(overlay, relative);
      return Join(band3::kWritesDevice, relative);
    case Route::kWrites:
      return Join(band3::kWritesDevice, relative);
  }
  return std::nullopt;
}

// Opens a directory several folders have (the writes folder, the import
// layers, the game data) as band3's listing of them all and hands the game its
// handle, as NtCreateFile/NtOpenFile would. False to let the SDK open the
// first folder's alone.
bool OpenMerged(PPCContext& ctx, uint8_t* base, const GameOverlay& overlay, const std::string& relative,
                uint32_t handle_out, uint32_t io_status, bool synchronous) {
  rex::kernel::IObjectTable* objects = band3::sdk::Objects();
  if (!objects || !handle_out) return false;
  fs::OpenOptions options;
  options.disposition = fs::Disposition::kOpen;
  options.access = fs::Access::kReadAccess;
  options.create_directory = true;
  // the folders that have the directory, in the order they win
  std::vector<std::string> devices;
  if (band3::content::PresenceIn(overlay.writes, relative) == Presence::kDirectory) {
    devices.push_back(band3::kWritesDevice);
  }
  const size_t data_layer = overlay.layers.read_only.size() - 1;
  bool data_listed = false;
  for (size_t i = 0; i < overlay.layers.read_only.size(); i++) {
    if (band3::content::PresenceInLayer(overlay.layers, i, relative) != Presence::kDirectory) continue;
    devices.push_back(overlay.LayerDevice(i));
    data_listed = i == data_layer;
  }
  if (devices.empty()) return false;
  auto first = overlay.fs->Open(Join(devices.front(), relative), options);
  if (!first) return false;
  std::vector<std::unique_ptr<fs::IFile>> others;
  for (size_t i = 1; i < devices.size(); i++) {
    auto opened = overlay.fs->Open(Join(devices[i], relative), options);
    if (!opened) return false;
    others.push_back(std::move(opened->file));
  }
  std::vector<std::string> hidden_in_last;
  if (data_listed && devices.size() > 1) hidden_in_last = band3::content::HiddenChildren(overlay.layers, relative);
  auto handle = objects->AddFile(
      band3::content::MergedDirectory(std::move(first->file), std::move(others), std::move(hidden_in_last)),
      synchronous, false);
  if (!handle) return false;
  static std::once_flag first_log;
  std::call_once(first_log, [&] {
    REXLOG_INFO("game:\\ overlay: game:\\{} lists {} folders' together", relative, devices.size());
  });
  REX_STORE_U32(handle_out, *handle);
  if (io_status) {
    REX_STORE_U32(io_status, 0);
    REX_STORE_U32(io_status + 4, kFileOpened);
  }
  ctx.r3.u64 = 0;
  return true;
}

// Sends an open (NtCreateFile, NtOpenFile) of a game:\ path where it goes;
// true when it was done here, else the attributes register may now name the
// rewritten path for the SDK's call
bool RouteOpenCall(PPCContext& ctx, uint8_t* base, PPCRegister& attributes_reg, const OpenIntent& intent,
                   uint32_t handle_out, uint32_t io_status, bool synchronous) {
  const GameOverlay* overlay = band3::ActiveGameOverlay();
  if (!overlay) return false;
  const uint32_t attributes_ptr = attributes_reg.u32;
  const std::string name = GuestName(base, attributes_ptr);
  if (name.empty()) return false;
  std::string relative;
  bool merged = false;
  const auto target = Target(*overlay, name, intent, relative, merged);
  if (!target) return false;
  if (merged && OpenMerged(ctx, base, *overlay, relative, handle_out, io_status, synchronous)) return true;
  if (const uint32_t rewritten = AttributesFor(base, attributes_ptr, *target)) {
    attributes_reg.u64 = rewritten;
    static std::once_flag first;
    std::call_once(first, [&] { REXLOG_INFO("game:\\ overlay: first open sent on, {} -> {}", name, *target); });
  } else {
    REXLOG_WARN("game:\\{}: the path is too long to send to {}", relative, *target);
  }
  return false;
}

}  // namespace

// NtCreateFile(handle_out, access, attributes, io_status, allocation_size,
// file_attributes, share_access, disposition, options)
extern "C" REX_FUNC(__imp__NtCreateFile) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__NtCreateFile");
  const uint32_t options = REX_LOAD_U32(ctx.r1.u32 + kNinthArgument);
  const OpenIntent intent = IntentFor(ctx.r4.u32, ctx.r10.u32, options);
  if (RouteOpenCall(ctx, base, ctx.r5, intent, ctx.r3.u32, ctx.r6.u32, (options & kFileSynchronousIo) != 0)) {
    return;
  }
  if (sdk) sdk(ctx, base);
}

// NtOpenFile(handle_out, access, attributes, io_status, share_access, options)
extern "C" REX_FUNC(__imp__NtOpenFile) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__NtOpenFile");
  const uint32_t options = ctx.r8.u32;
  const OpenIntent intent = IntentFor(ctx.r4.u32, kFileOpen, options);
  if (RouteOpenCall(ctx, base, ctx.r5, intent, ctx.r3.u32, ctx.r6.u32, (options & kFileSynchronousIo) != 0)) {
    return;
  }
  if (sdk) sdk(ctx, base);
}

// NtQueryFullAttributesFile(attributes, information): a file the writes
// folder has is its; a directory both have, the writes folder's
extern "C" REX_FUNC(__imp__NtQueryFullAttributesFile) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__NtQueryFullAttributesFile");
  if (const GameOverlay* overlay = band3::ActiveGameOverlay()) {
    const std::string name = GuestName(base, ctx.r3.u32);
    std::string relative;
    bool merged = false;
    const auto target = name.empty() ? std::nullopt : Target(*overlay, name, OpenIntent{}, relative, merged);
    if (target) {
      if (const uint32_t rewritten = AttributesFor(base, ctx.r3.u32, *target)) ctx.r3.u64 = rewritten;
    }
  }
  if (sdk) sdk(ctx, base);
}

// NtSetInformationFile(handle, io_status, information, length, class): a
// rename to a game:\ path goes to the writes folder, where the file renamed is
// (the game data's can't be renamed)
extern "C" REX_FUNC(__imp__NtSetInformationFile) {
  static band3::SdkFunction* const sdk = band3::SdkExport("__imp__NtSetInformationFile");
  const GameOverlay* overlay = band3::ActiveGameOverlay();
  const uint32_t info_ptr = ctx.r5.u32;
  if (overlay && info_ptr && ctx.r7.u32 == rex::kernel::XFileRenameInformation &&
      ctx.r6.u32 >= sizeof(rex::kernel::X_FILE_RENAME_INFORMATION)) {
    const auto* info = reinterpret_cast<const rex::kernel::X_FILE_RENAME_INFORMATION*>(base + info_ptr);
    const uint32_t chars = info->ansi_string.pointer;
    const uint16_t length = info->ansi_string.length;
    if (NoRoot(info->root_dir_handle) && chars && length) {
      const std::string name(reinterpret_cast<const char*>(base + chars), length);
      if (const auto relative = band3::content::GameRelativePath(name, overlay->game_device)) {
        MakeParents(*overlay, *relative);
        const uint32_t block = Scratch();
        const std::string target = Join(band3::kWritesDevice, *relative);
        // the rename information first (16 bytes), its name after it
        if (block && target.size() + 0x20 <= kScratchSize) {
          auto* renamed = reinterpret_cast<rex::kernel::X_FILE_RENAME_INFORMATION*>(base + block);
          renamed->replace_existing = uint32_t(info->replace_existing);
          renamed->root_dir_handle = 0;
          std::memcpy(base + block + 0x10, target.data(), target.size());
          renamed->ansi_string.length = uint16_t(target.size());
          renamed->ansi_string.maximum_length = uint16_t(target.size());
          renamed->ansi_string.pointer = block + 0x10;
          ctx.r5.u64 = block;
          ctx.r6.u64 = sizeof(rex::kernel::X_FILE_RENAME_INFORMATION);
        }
      }
    }
  }
  if (sdk) sdk(ctx, base);
}
