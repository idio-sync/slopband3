#include "content_hooks.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/kernel/object/object_table.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/types/content.h>
#include <rex/kernel/types/io.h>
#include <rex/kernel/types/status.h>
#include <rex/logging/logger.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/hook.h>
#include <rex/types.h>
#include <rex/xam/content_manager.h>
#include <rex/xam/device.h>

#include "enumerated_items.h"
#include "generated/band3_init.h"
#include "live_content.h"
#include "profiles.h"
#include "src/Game/song_cache_files.h"
#include "src/Hooks/achievement_hooks.h"
#include "src/sdk_compat/kernel.h"
#include "src/sdk_export.h"

// RB3 lists DLC and custom songs through XContentCreateCrossTitleEnumerator,
// opens them through XContentCrossTitleCreate, and opens its saves and closes
// both through these XAM exports. band3 takes them over so it can serve
// packages from content folders (live_content.cpp) and each pad's own
// profile's content (profiles.h), and hands everything else to the SDK's own.
//
// rexglue v0.11 keeps its enumerator class to itself, so band3 can't add items
// to one. Instead the SDK makes the enumerator the game asked for (its object
// and guest block are what the game expects), band3 reads the SDK's items out
// through the SDK's XamEnumerate and adds its own, and band3 hands out that
// list for the handle from then on: through XamEnumerate (a profile's
// content), and through XAM's XamAppEnumerateContentAggregate message
// (XMsgInProcessCall), which RB3 reads its cross-title lists with.

extern "C" void __imp__XContentCreateCrossTitleEnumerator(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__XContentCrossTitleCreate(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__XboxContent__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__rex_sub_8283F340(PPCContext& ctx, uint8_t* base);
REX_EXTERN(IsCurrentTitleId);
REX_EXTERN(IsAlternateTitleId);

namespace {

using band3::SdkFunction;
using rex::u32;
using rex::u64;
namespace kx = rex::kernel;
using kx::XCONTENT_AGGREGATE_DATA;
using kx::XCONTENT_DATA;
using kx::XContentType;

// set before the game makes a content call: OnTitleLaunch aborts if any is missing
SdkFunction* g_sdk_create_ex = nullptr;
SdkFunction* g_sdk_close = nullptr;
SdkFunction* g_sdk_get_creator = nullptr;
SdkFunction* g_sdk_create_enumerator = nullptr;
SdkFunction* g_sdk_delete = nullptr;
SdkFunction* g_sdk_enumerate = nullptr;

constexpr u32 kHdd = static_cast<u32>(rex::xam::DummyDeviceID::kHDD);
// X_KENUMERATOR's items_per_enumerate, in the enumerator's guest block
constexpr u32 kItemsPerEnumerateOffset = 0x10;

// --- enumerators band3 serves -----------------------------------------------

// forgotten when the game closes the handle (the NtClose hook below)
band3::content::ServedEnumerators g_served;

u32 GuestBlockOf(u32 handle) {
    rex::kernel::IObjectTable* objects = band3::sdk::Objects();
    if (!objects) return 0;
    const auto pin = objects->Get(handle);
    return pin ? pin.GetGuestAddress() : 0;
}

// the items band3 serves for `handle`, if it took that enumerator over
std::shared_ptr<band3::content::EnumeratedItems> ServedItems(u32 handle) {
    return g_served.Find(handle, GuestBlockOf(handle));
}

// Takes the SDK enumerator `handle` over: its items, if `keep_sdk_items`, read
// out through the SDK's XamEnumerate, then `extra`. False, leaving it the SDK's,
// if it has no guest block to read its size from.
bool Adopt(PPCContext& ctx, uint8_t* base, u32 handle, size_t item_size, bool keep_sdk_items,
           const std::vector<std::vector<uint8_t>>& extra) {
    const u32 block = GuestBlockOf(handle);
    if (!block || !g_sdk_enumerate) return false;
    const u32 per_enumerate = REX_LOAD_U32(block + kItemsPerEnumerateOffset);
    auto items = std::make_shared<band3::content::EnumeratedItems>(item_size, per_enumerate);
    if (keep_sdk_items) {
        rex::kernel::ISystemHeap* heap = band3::sdk::SystemHeap();
        const u32 size = u32(items->item_size() * items->per_enumerate());
        const u32 buffer = heap ? heap->SystemHeapAlloc(size + 8) : 0;
        if (!buffer) return false;
        const u32 count_ptr = buffer + ((size + 3) & ~3u);
        for (;;) {
            PPCContext call = ctx;
            call.r3.u64 = handle;
            call.r4.u64 = 0;
            call.r5.u64 = buffer;
            call.r6.u64 = size;
            call.r7.u64 = count_ptr;
            call.r8.u64 = 0;
            REX_STORE_U32(count_ptr, 0);
            g_sdk_enumerate(call, base);
            const u32 count = REX_LOAD_U32(count_ptr);
            if (call.r3.u32 != 0 || count == 0) break;
            for (u32 i = 0; i < count; i++) items->Append(base + buffer + i * item_size);
        }
        heap->SystemHeapFree(buffer);
    }
    for (const auto& item : extra) items->Append(item.data());
    REXLOG_DEBUG("content: enumerator {:#x} (block {:#x}, {} per enumerate) served by band3", handle, block,
                 per_enumerate);
    g_served.Add(handle, block, std::move(items));
    return true;
}

template <typename T>
std::vector<uint8_t> Bytes(const T& item, size_t size = sizeof(T)) {
    std::vector<uint8_t> bytes(size);
    std::memcpy(bytes.data(), &item, size);
    return bytes;
}

// --- band3's live packages ----------------------------------------------------

const XCONTENT_DATA* ContentData(uint8_t* base, u32 addr) {
    return addr ? reinterpret_cast<const XCONTENT_DATA*>(base + addr) : nullptr;
}

std::string GuestString(uint8_t* base, u32 addr) {
    return addr ? std::string(reinterpret_cast<const char*>(base + addr)) : std::string();
}

// the package data names, if it is one of band3's
const band3::content::Package* LivePackage(const XCONTENT_DATA* data) {
    if (!data) return nullptr;
    const auto* package = band3::content::FindLivePackage(data->GetFileName());
    if (!package) return nullptr;
    return package->header.content_type == static_cast<u32>(data->content_type.Get()) ? package : nullptr;
}

// completes a call as the SDK does: through the overlapped if there is one
u32 Complete(MappedVoid overlapped_ptr, kx::X_RESULT result) {
    if (!overlapped_ptr) return result;
    if (rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped()) {
        dispatcher->Complete(overlapped_ptr.GetGuestAddress(),
                             kx::CompletionOptions{.result = result,
                                                   .extended_error = kx::XHRESULTFromWin32(result),
                                                   .length = 0});
    }
    return kx::X_ERROR_IO_PENDING;
}

// Opens one of band3's packages as `root`. They're read-only, so only the modes
// that open what's there do.
kx::CompletionOptions OpenLive(const band3::content::Package& package, u32 mode, const std::string& root) {
    constexpr kx::X_RESULT kErrorFileCorrupt = 0x00000570;
    constexpr u32 kOpen = 2;
    kx::X_RESULT result = kx::X_ERROR_ACCESS_DENIED;
    u32 disposition = 0;
    if (mode == 3 || mode == 4) {  // OPEN_EXISTING, OPEN_ALWAYS
        if (band3::content::MountLivePackage(package, root)) {
            result = kx::X_ERROR_SUCCESS;
            disposition = kOpen;
        } else {
            result = kErrorFileCorrupt;
        }
    }
    REXLOG_DEBUG("content: opened {} as {}: -> {:#x}", package.header.content_id, root, result);
    return kx::CompletionOptions{.result = result,
                                 .extended_error = kx::XHRESULTFromWin32(result),
                                 .length = disposition};
}

// XamContentCreateEx for one of band3's packages
u32 CreateLive(u32 user_index, MappedString root_name, MappedVoid content_data_ptr, u32 flags,
               MappedU32 disposition_ptr, MappedU32 license_mask_ptr, u32 cache_size,
               u64 content_size, MappedVoid overlapped_ptr) {
    const auto* package = LivePackage(content_data_ptr.As<const XCONTENT_DATA*>());
    auto run = [package, mode = flags & 0xF, root = std::string(root_name.GetValue()), disposition_ptr,
                license_mask_ptr]() mutable -> kx::CompletionOptions {
        const kx::CompletionOptions opened = OpenLive(*package, mode, root);
        if (license_mask_ptr && opened.result == kx::X_ERROR_SUCCESS) {
            *license_mask_ptr = package->header.license_mask;
        }
        if (disposition_ptr) *disposition_ptr = *opened.length;
        return opened;
    };
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    if (!overlapped_ptr || !dispatcher) return run().result;
    if (disposition_ptr) *disposition_ptr = 0;
    dispatcher->CompleteDeferred(overlapped_ptr.GetGuestAddress(), std::move(run));
    return kx::X_ERROR_IO_PENDING;
}

// RB3 opens its packages one after another, each once the last is open, and the
// SDK's deferred completion waits 100 ms before it starts: over a minute for a
// folder of 650. So band3 opens them on a thread of its own, and XboxContent::Poll
// completes the call. It can't complete as it's made: RB3 only tells its song
// manager about a mount it saw pending first, and without that a song's files are
// looked for in the game's own archive instead of the package.
struct PendingOpen {
    std::future<kx::CompletionOptions> opened;
    MappedU32 license_mask;
    u32 license = 0;
};
// by overlapped; the game's thread alone makes these calls and polls them
std::unordered_map<u32, PendingOpen> g_pending_opens;

// XContentCrossTitleCreate for one of band3's packages, as XboxContent::Poll
// calls it: always with an overlapped, and for no disposition
u32 CrossTitleCreateLive(u32 user_index, MappedString root_name, MappedVoid content_data_ptr, u32 flags,
                         MappedU32 disposition_ptr, MappedU32 license_mask_ptr, u32 cache_size,
                         u64 content_size, MappedVoid overlapped_ptr) {
    const auto* package = LivePackage(content_data_ptr.As<const XCONTENT_DATA*>());
    std::packaged_task<kx::CompletionOptions()> open(
        [package, mode = flags & 0xF, root = std::string(root_name.GetValue())] {
            return OpenLive(*package, mode, root);
        });
    kx::XOverlappedSetResult(overlapped_ptr.As<void*>(), kx::X_ERROR_IO_PENDING);
    g_pending_opens.insert_or_assign(
        overlapped_ptr.GetGuestAddress(),
        PendingOpen{open.get_future(), license_mask_ptr, package->header.license_mask});
    std::thread(std::move(open)).detach();
    return kx::X_ERROR_IO_PENDING;
}

// completes the call made with this overlapped, if its package is open by now
void CompleteOpen(u32 overlapped) {
    const auto it = g_pending_opens.find(overlapped);
    if (it == g_pending_opens.end()) return;
    if (it->second.opened.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    if (!dispatcher) return;
    PendingOpen pending = std::move(it->second);
    g_pending_opens.erase(it);
    const kx::CompletionOptions opened = pending.opened.get();
    if (pending.license_mask && opened.result == kx::X_ERROR_SUCCESS) {
        *pending.license_mask = pending.license;
    }
    dispatcher->Complete(overlapped, opened);
}

u32 CloseLive(MappedString, MappedVoid overlapped_ptr) {
    return Complete(overlapped_ptr, kx::X_ERROR_SUCCESS);
}

u32 GetCreatorLive(u32, MappedVoid, MappedU32 is_creator_ptr, MappedU64 creator_xuid_ptr,
                   MappedVoid overlapped_ptr) {
    if (is_creator_ptr) *is_creator_ptr = 0;
    if (creator_xuid_ptr) *creator_xuid_ptr = 0;
    return Complete(overlapped_ptr, kx::X_ERROR_SUCCESS);
}

// --- content per profile --------------------------------------------------------
// The SDK keeps one profile's content (its XUID's folder) whatever pad asks,
// so for a pad signed in with another of band3's profiles these answer under
// that profile's XUID, through the SDK's content manager, as the SDK's own
// exports do for its XUID (adapted from rexglue v0.10.1/v0.11.0,
// src/xam/xam_content.cpp, BSD). The song cache and the game's global options
// are everyone's: they stay in the SDK profile's folder, whoever is player 1.

rex::xam::IContentManager* Content() {
    rex::kernel::TitleRuntime* runtime = band3::sdk::Runtime();
    return runtime ? &runtime->GetContentManager() : nullptr;
}

// the pad's profile's XUID, when it isn't the SDK's; 0 for the SDK to answer
uint64_t PadXuid(u32 user) {
    if (user >= u32(band3::profiles::kPads)) return 0;
    const auto profile = band3::profiles::Live().OnPad(int(user));
    if (!profile || profile->xuid == band3::profiles::kSdkXuid) return 0;
    return profile->xuid;
}

// content every profile shares, kept in the SDK profile's folder
bool Shared(std::string_view file_name) {
    return band3::song_cache::IsSongCache(file_name) || file_name == "globaloptions";
}

// the XUID band3 answers `data` under for `user`, 0 for the SDK to answer
uint64_t ContentXuid(u32 user, const XCONTENT_DATA* data) {
    if (!data) return 0;
    if (data->content_type == XContentType::kMarketplaceContent) return 0;
    if (Shared(data->GetFileName())) return 0;
    return PadXuid(user);
}

template <typename T>
kx::X_RESULT ResultOf(const rex::Result<T>& result) {
    if (result) return kx::X_ERROR_SUCCESS;
    return result.error().code ? kx::X_RESULT(result.error().code) : kx::X_ERROR_FUNCTION_FAILED;
}

enum class Disposition : u32 { kUnknown = 0, kCreate = 1, kOpen = 2 };

// XamContentCreateEx under the pad's profile
u32 CreateForProfile(u32 user_index, MappedString root_name, MappedVoid content_data_ptr, u32 flags,
                     MappedU32 disposition_ptr, MappedU32 license_mask_ptr, u32 cache_size,
                     u64 content_size, MappedVoid overlapped_ptr) {
    const uint64_t xuid = ContentXuid(user_index, content_data_ptr.As<const XCONTENT_DATA*>());
    const XCONTENT_AGGREGATE_DATA content_data(*content_data_ptr.As<const XCONTENT_DATA*>());
    rex::xam::IContentManager* content = Content();
    if (!content) return kx::X_ERROR_FUNCTION_FAILED;
    if (overlapped_ptr && disposition_ptr) *disposition_ptr = 0;
    auto run = [content, xuid, root = std::string(root_name.GetValue()), flags, content_data,
                disposition_ptr, license_mask_ptr]() mutable -> kx::CompletionOptions {
        kx::X_RESULT result = kx::X_ERROR_INVALID_PARAMETER;
        Disposition disposition = Disposition::kUnknown;
        const bool exists = content->HasContent(xuid, content_data);
        switch (flags & 0xF) {
        case 1:  // CREATE_NEW
            if (exists) {
                result = kx::X_ERROR_ALREADY_EXISTS;
            } else {
                disposition = Disposition::kCreate;
            }
            break;
        case 2:  // CREATE_ALWAYS
            (void)content->CloseContent(root);
            if (exists && !content->DeleteContent(xuid, content_data)) {
                result = kx::X_ERROR_ACCESS_DENIED;
                break;
            }
            disposition = Disposition::kCreate;
            break;
        case 3:  // OPEN_EXISTING
            if (!exists) {
                result = kx::X_ERROR_PATH_NOT_FOUND;
            } else {
                disposition = Disposition::kOpen;
            }
            break;
        case 4:  // OPEN_ALWAYS
            disposition = exists ? Disposition::kOpen : Disposition::kCreate;
            break;
        case 5:  // TRUNCATE_EXISTING
            if (!exists) {
                result = kx::X_ERROR_PATH_NOT_FOUND;
            } else {
                (void)content->CloseContent(root);
                if (!content->DeleteContent(xuid, content_data)) {
                    result = kx::X_ERROR_ACCESS_DENIED;
                } else {
                    disposition = Disposition::kCreate;
                }
            }
            break;
        default: break;
        }
        u32 license = 0;
        if (disposition == Disposition::kCreate) {
            result = ResultOf(content->CreateContent(root, xuid, content_data));
            if (result == kx::X_ERROR_SUCCESS) (void)content->WriteContentHeaderFile(xuid, content_data);
        } else if (disposition == Disposition::kOpen) {
            const auto opened = content->OpenContent(root, xuid, content_data);
            result = ResultOf(opened);
            if (opened) license = *opened;
        }
        if (license_mask_ptr && result == kx::X_ERROR_SUCCESS) *license_mask_ptr = license;
        if (disposition_ptr) *disposition_ptr = static_cast<u32>(disposition);
        REXLOG_INFO("content: {} {} as {} for profile {}: -> {:#x}",
                    disposition == Disposition::kCreate ? "made" : "opened", content_data.GetFileName(), root,
                    band3::profiles::XuidText(xuid), result);
        return kx::CompletionOptions{.result = result,
                                     .extended_error = kx::XHRESULTFromWin32(result),
                                     .length = static_cast<u32>(disposition)};
    };
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    if (!overlapped_ptr || !dispatcher) return run().result;
    dispatcher->CompleteDeferred(overlapped_ptr.GetGuestAddress(), std::move(run));
    return kx::X_ERROR_IO_PENDING;
}

// XamContentGetCreator under the pad's profile: a profile makes its own saves
u32 GetCreatorForProfile(u32 user_index, MappedVoid content_data_ptr, MappedU32 is_creator_ptr,
                         MappedU64 creator_xuid_ptr, MappedVoid overlapped_ptr) {
    const uint64_t xuid = ContentXuid(user_index, content_data_ptr.As<const XCONTENT_DATA*>());
    const XCONTENT_AGGREGATE_DATA content_data(*content_data_ptr.As<const XCONTENT_DATA*>());
    rex::xam::IContentManager* content = Content();
    kx::X_RESULT result = kx::X_ERROR_SUCCESS;
    if (content && content->HasContent(xuid, content_data)) {
        const bool save = content_data.content_type == XContentType::kSavedGame;
        if (is_creator_ptr) *is_creator_ptr = save ? 1 : 0;
        if (creator_xuid_ptr) *creator_xuid_ptr = save ? xuid : 0;
    } else {
        result = kx::X_ERROR_PATH_NOT_FOUND;
    }
    return Complete(overlapped_ptr, result);
}

// XamContentDelete under the pad's profile
u32 DeleteForProfile(u32 user_index, MappedVoid content_data_ptr, MappedVoid overlapped_ptr) {
    const uint64_t xuid = ContentXuid(user_index, content_data_ptr.As<const XCONTENT_DATA*>());
    const XCONTENT_AGGREGATE_DATA content_data(*content_data_ptr.As<const XCONTENT_DATA*>());
    rex::xam::IContentManager* content = Content();
    const kx::X_RESULT result = content ? ResultOf(content->DeleteContent(xuid, content_data))
                                        : kx::X_ERROR_FUNCTION_FAILED;
    return Complete(overlapped_ptr, result);
}

// a pad's profile's content of `type`: its own, the shared content (the SDK
// profile's), then the common content (XUID 0), as the SDK lists its own
std::vector<std::vector<uint8_t>> ProfileItems(uint64_t xuid, u32 type) {
    std::vector<std::vector<uint8_t>> items;
    rex::xam::IContentManager* content = Content();
    if (!content) return items;
    const auto content_type = XContentType(type);
    for (const auto& item : content->ListContent(kHdd, xuid, content_type)) {
        if (!Shared(item.GetFileName())) items.push_back(Bytes<XCONTENT_DATA>(item));
    }
    for (const auto& item : content->ListContent(kHdd, band3::profiles::kSdkXuid, content_type)) {
        if (Shared(item.GetFileName())) items.push_back(Bytes<XCONTENT_DATA>(item));
    }
    for (const auto& item : content->ListContent(kHdd, 0, content_type)) {
        items.push_back(Bytes<XCONTENT_DATA>(item));
    }
    return items;
}

}  // namespace

namespace band3::content {

bool ResolveSdkContentExports() {
    auto find = [](const char* name, SdkFunction*& out) {
        out = band3::SdkExport(name);
        return out != nullptr;
    };
    bool ok = find("__imp__XamContentCreateEx", g_sdk_create_ex);
    ok &= find("__imp__XamContentClose", g_sdk_close);
    ok &= find("__imp__XamContentGetCreator", g_sdk_get_creator);
    ok &= find("__imp__XamContentCreateEnumerator", g_sdk_create_enumerator);
    ok &= find("__imp__XamContentDelete", g_sdk_delete);
    ok &= find("__imp__XamEnumerate", g_sdk_enumerate);
    return ok;
}

}  // namespace band3::content

// XamEnumerate(handle, flags, buffer, buffer_length, items_returned, overlapped):
// band3's list for an enumerator it took over, the SDK's for the rest
extern "C" REX_FUNC(__imp__XamEnumerate) {
    const u32 handle = ctx.r3.u32;
    auto items = ServedItems(handle);
    if (!items) {
        if (g_sdk_enumerate) {
            g_sdk_enumerate(ctx, base);
        } else {
            ctx.r3.u64 = kx::X_ERROR_INVALID_HANDLE;
        }
        REXLOG_DEBUG("content: XamEnumerate {:#x} (block {:#x}) the SDK's -> {:#x}", handle, GuestBlockOf(handle),
                     ctx.r3.u32);
        return;
    }
    const u32 buffer = ctx.r5.u32, returned = ctx.r7.u32, overlapped = ctx.r8.u32;
    if (!buffer) {
        ctx.r3.u64 = kx::X_ERROR_INVALID_PARAMETER;
        return;
    }
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    if (!overlapped || !dispatcher) {
        u32 count = 0;
        u32 result;
        {
            std::lock_guard lock(g_served.mutex());
            result = items->Take(base + buffer, &count);
        }
        if (returned) REX_STORE_U32(returned, result == 0 ? count : 0);
        ctx.r3.u64 = result;
        REXLOG_DEBUG("content: XamEnumerate {:#x} band3's: {} items -> {:#x}", handle, count, result);
        return;
    }
    REXLOG_DEBUG("content: XamEnumerate {:#x} band3's, overlapped {:#x}: deferred", handle, overlapped);
    dispatcher->CompleteDeferred(overlapped, [items, buffer, base, handle]() -> kx::CompletionOptions {
        u32 count = 0;
        u32 result;
        {
            std::lock_guard lock(g_served.mutex());
            result = items->Take(base + buffer, &count);
        }
        REXLOG_DEBUG("content: XamEnumerate {:#x} band3's, overlapped: {} items -> {:#x}", handle, count, result);
        return kx::CompletionOptions{.result = result == 0 ? kx::X_ERROR_SUCCESS : kx::X_ERROR_FUNCTION_FAILED,
                                     .extended_error = kx::XHRESULTFromWin32(result),
                                     .length = count};
    });
    ctx.r3.u64 = kx::X_ERROR_IO_PENDING;
}

// XMsgInProcessCall(app, message, data, length): RB3 reads its cross-title
// lists (band3's packages among them) through XAM app 0xFE's message 0x2000E,
// XamAppEnumerateContentAggregate, one item a call, from a XAM task, not
// through XamEnumerate; for an enumerator band3 serves, the item is band3's.
// The SDK answers every other message.
extern "C" REX_FUNC(__imp__XMsgInProcessCall) {
    static SdkFunction* const sdk = band3::SdkExport("__imp__XMsgInProcessCall");
    constexpr u32 kXamApp = 0xFE;
    constexpr u32 kEnumerateContentAggregate = 0x0002000E;
    const u32 app = ctx.r3.u32, message = ctx.r4.u32, data = ctx.r5.u32;
    if (app == kXamApp && message == kEnumerateContentAggregate && data) {
        // the message's data: user, unknown, the enumerator's stash (a magic,
        // then its handle), the item buffer and its size, unknown, a count
        // out, unknown
        const u32 stash = REX_LOAD_U32(data + 0x08), buffer = REX_LOAD_U32(data + 0x0C);
        const u32 size = REX_LOAD_U32(data + 0x10), length_out = REX_LOAD_U32(data + 0x18);
        const u32 handle = stash ? REX_LOAD_U32(stash + 4) : 0;
        if (auto items = handle ? ServedItems(handle) : nullptr; items && buffer) {
            u32 length = 0;
            u32 result;
            {
                std::lock_guard lock(g_served.mutex());
                result = items->TakeAggregate(base + buffer, size, &length);
            }
            if (length_out) REX_STORE_U32(length_out, length);
            REXLOG_DEBUG("content: aggregate enumerate {:#x} band3's: {} item -> {:#x}", handle, length, result);
            ctx.r3.u64 = result;
            return;
        }
    }
    // an achievement write sent this way too (achievement_hooks.h)
    band3::achievements::BeforeMessage(app, message, data, ctx.r6.u32, base);
    if (sdk) {
        sdk(ctx, base);
    } else {
        ctx.r3.u64 = 0x80004005;  // E_FAIL
    }
}

extern "C" REX_FUNC(XContentCreateCrossTitleEnumerator) {
    const u32 user = ctx.r3.u32, device = ctx.r4.u32, type = ctx.r5.u32;
    const u32 handle_out = ctx.r9.u32;
    __imp__XContentCreateCrossTitleEnumerator(ctx, base);
    REXLOG_DEBUG("content: cross-title enumerator user {} device {} type {} -> {:#x}", user, device,
                 type, ctx.r3.u32);
    // RB3 asks for each type as user 0 and again as any user (0xFF); band3's
    // packages belong to no user, so they go in the second, once each
    if (ctx.r3.u32 != 0 || user != 0xFF || handle_out == 0) return;
    if (device != 0 && device != kHdd) return;
    std::vector<std::vector<uint8_t>> extra;
    for (const auto& package : band3::content::LivePackages()) {
        if (package.header.content_type != type) continue;
        XCONTENT_AGGREGATE_DATA item{};
        item.device_id = kHdd;
        item.content_type = static_cast<XContentType>(type);
        item.title_id = package.header.title_id;  // RB3's, or Rock Band's or Rock Band 2's
        item.xuid = 0;
        item.SetDisplayName(package.header.display_name);
        item.SetFileName(package.header.content_id);
        extra.push_back(Bytes(item));
    }
    if (extra.empty()) return;
    const u32 handle = REX_LOAD_U32(handle_out);
    if (Adopt(ctx, base, handle, sizeof(XCONTENT_AGGREGATE_DATA), true, extra)) {
        REXLOG_INFO("content: listed {} packages of type {}", extra.size(), type);
    } else {
        REXLOG_WARN("content: can't add band3's {} packages of type {} to the game's list", extra.size(), type);
    }
}

// XContentEnumerateCrossTitle(enumerator, XCONTENT_CROSS_TITLE_DATA* item, size,
// DWORD* returned, overlapped): the next item of a cross-title list. It asks
// XAM for each from a XAM task, a new thread for every item, and RB3 lists its
// content again at the start and each time songs are added: nearly 3 s of that
// for 1,700 packages. The items of a list band3 serves are here already, so
// it's answered at once, as the task (0x8283F238) answers it. RB3 always gives
// an overlapped, and looks at it the next time it polls.
extern "C" REX_FUNC(rex_sub_8283F340) {
    // XCONTENT_CROSS_TITLE_DATA: an XCONTENT_DATA, then the title it's for
    constexpr u32 kItemSize = 312, kItemTitleId = 308;
    constexpr u32 kAggregateTitleId = offsetof(XCONTENT_AGGREGATE_DATA, title_id);
    constexpr u32 kNotDone = 0x0000065B;  // ERROR_FUNCTION_FAILED
    const u32 handle = ctx.r3.u32, buffer = ctx.r4.u32, size = ctx.r5.u32;
    const u32 returned = ctx.r6.u32, overlapped = ctx.r7.u32;
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    auto items = buffer && size == kItemSize && overlapped && dispatcher ? ServedItems(handle) : nullptr;
    if (!items) {
        __imp__rex_sub_8283F340(ctx, base);
        return;
    }
    std::array<uint8_t, 512> item;
    u32 result, length = 0;
    while (true) {
        {
            std::lock_guard lock(g_served.mutex());
            result = items->TakeAggregate(item.data(), u32(item.size()), &length);
        }
        if (result != 0) break;
        // only titles the game says it reads, as the task has it
        const u32 title = rex::byte_swap(*reinterpret_cast<const u32*>(item.data() + kAggregateTitleId));
        PPCContext call = ctx;
        call.r3.u64 = title;
        IsCurrentTitleId(call, base);
        if (!call.r3.u32) {
            call.r3.u64 = title;
            IsAlternateTitleId(call, base);
            if (!call.r3.u32) continue;
        }
        std::memcpy(base + buffer, item.data(), kItemTitleId);
        REX_STORE_U32(buffer + kItemTitleId, title);
        if (returned) REX_STORE_U32(returned, 1);
        break;
    }
    dispatcher->Complete(overlapped, kx::CompletionOptions{.result = result == 0 ? kx::X_ERROR_SUCCESS : kNotDone,
                                                           .extended_error = result,
                                                           .length = length});
    ctx.r3.u64 = kx::X_ERROR_IO_PENDING;
}

// RB3 opens what the cross-title enumerator listed through this (recompiled)
// function, which looks XamContentCreateInternal up in the SDK's own registry,
// so band3's packages are opened here; it takes XamContentCreateEx's arguments.
// Only XboxContent::Poll calls it.
extern "C" REX_FUNC(XContentCrossTitleCreate) {
    const auto* data = ContentData(base, ctx.r5.u32);
    if (LivePackage(data)) {
        rex::ppc::GuestToHostThunk<CrossTitleCreateLive>(ctx, base);
        return;
    }
    const std::string root_name = GuestString(base, ctx.r4.u32);
    const std::string file = data ? data->GetFileName() : std::string();
    const u32 flags = ctx.r6.u32;
    // the SDK's own mount won't replace band3's link for the root
    band3::content::UnmountLiveRoot(root_name);
    __imp__XContentCrossTitleCreate(ctx, base);
    REXLOG_DEBUG("content: cross-title create root '{}' file '{}' flags {:#x} -> {:#x}", root_name,
                 file, flags & 0xF, ctx.r3.u32);
}

// XboxContent::Poll(XboxContent*): asks for its package to be opened, then checks
// its overlapped each time
extern "C" REX_FUNC(XboxContent__Poll) {
    constexpr u32 kXboxContent_Overlapped = 4;
    CompleteOpen(REX_LOAD_U32(ctx.r3.u32 + kXboxContent_Overlapped));
    __imp__XboxContent__Poll(ctx, base);
}

// XamContentCreateEnumerator(user, device, type, flags, items_per_enumerate,
// buffer_size_ptr, handle_out): for a pad with another of band3's profiles,
// the SDK's enumerator listing that profile's content
extern "C" REX_FUNC(__imp__XamContentCreateEnumerator) {
    const u32 user = ctx.r3.u32, device = ctx.r4.u32, type = ctx.r5.u32, flags = ctx.r6.u32;
    const u32 handle_out = ctx.r9.u32;
    const uint64_t xuid = PadXuid(user);
    (*g_sdk_create_enumerator)(ctx, base);
    REXLOG_DEBUG("content: XamContentCreateEnumerator user {} device {} type {} flags {:#x} -> {:#x}",
                 user, device, type, flags, ctx.r3.u32);
    if (!xuid || ctx.r3.u32 != 0 || !handle_out) return;
    if (device != 0 && device != kHdd) return;
    const auto items = ProfileItems(xuid, type);
    if (!Adopt(ctx, base, REX_LOAD_U32(handle_out), sizeof(XCONTENT_DATA), false, items)) {
        REXLOG_WARN("content: player {}'s profile's content isn't listed; the SDK profile's is", user + 1);
        return;
    }
    REXLOG_DEBUG("content: listed {} items of type {} for profile {}", items.size(), type,
                 band3::profiles::XuidText(xuid));
}

extern "C" REX_FUNC(__imp__XamContentCreateEx) {
    const u32 user = ctx.r3.u32, flags = ctx.r6.u32;
    const std::string root_name = GuestString(base, ctx.r4.u32);
    const auto* data = ContentData(base, ctx.r5.u32);
    const std::string file = data ? data->GetFileName() : std::string();
    const u32 type = data ? static_cast<u32>(data->content_type.Get()) : 0;
    if (LivePackage(data)) {
        rex::ppc::GuestToHostThunk<CreateLive>(ctx, base);
        return;
    }
    // the SDK's own mount won't replace band3's link for the root
    band3::content::UnmountLiveRoot(root_name);
    if (ContentXuid(user, data)) {
        rex::ppc::GuestToHostThunk<CreateForProfile>(ctx, base);
        return;
    }
    (*g_sdk_create_ex)(ctx, base);
    REXLOG_DEBUG("content: CreateEx user {} root '{}' file '{}' type {} flags {:#x} -> {:#x}", user,
                 root_name, file, type, flags & 0xF, ctx.r3.u32);
}

extern "C" REX_FUNC(__imp__XamContentClose) {
    const std::string root_name = GuestString(base, ctx.r3.u32);
    if (band3::content::UnmountLiveRoot(root_name)) {
        rex::ppc::GuestToHostThunk<CloseLive>(ctx, base);
        REXLOG_DEBUG("content: closed {}", root_name);
        return;
    }
    (*g_sdk_close)(ctx, base);
    REXLOG_DEBUG("content: Close root '{}' -> {:#x}", root_name, ctx.r3.u32);
}

extern "C" REX_FUNC(__imp__XamContentGetCreator) {
    const u32 user = ctx.r3.u32;
    const auto* data = ContentData(base, ctx.r4.u32);
    if (LivePackage(data)) {
        rex::ppc::GuestToHostThunk<GetCreatorLive>(ctx, base);
        return;
    }
    if (ContentXuid(user, data)) {
        rex::ppc::GuestToHostThunk<GetCreatorForProfile>(ctx, base);
        return;
    }
    (*g_sdk_get_creator)(ctx, base);
}

// NtClose(handle): an enumerator band3 served is forgotten as it closes, since
// v0.11 gives its handle (and likely its guest block) to the next object
extern "C" REX_FUNC(__imp__NtClose) {
    static SdkFunction* const sdk = band3::SdkExport("__imp__NtClose");
    g_served.Close(ctx.r3.u32);
    if (sdk) sdk(ctx, base);
}

extern "C" REX_FUNC(__imp__XamContentDelete) {
    if (ContentXuid(ctx.r3.u32, ContentData(base, ctx.r4.u32))) {
        rex::ppc::GuestToHostThunk<DeleteForProfile>(ctx, base);
        return;
    }
    (*g_sdk_delete)(ctx, base);
}
