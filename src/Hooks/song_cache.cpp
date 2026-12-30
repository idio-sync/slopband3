#include "src/sdk_compat/filesystem.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>
#include "src/Game/SongCache.h"
#include "src/Game/song_cache_files.h"
#include "src/Hooks/song_cache_memory.h"

// Which song cache the game mounted, from CacheMgrXbox::MountAsync, as
// RB3Enhanced finds it (source/xbox360_content.c), and deleting it.

extern "C" void __imp__CacheMgrXbox__MountAsync(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CacheXbox__ThreadWrite(PPCContext& ctx, uint8_t* base);

namespace band3::song_cache {

namespace {

// CacheIDXbox: {vtable, String mStrCacheName, XCONTENT_DATA mContentData}
constexpr uint32_t kCacheID_ContentData = 0x10;
// XCONTENT_DATA: {device_id, content_type, display_name[128] (UTF-16), file_name[42]}
constexpr uint32_t kContentData_Type = 0x4;
constexpr uint32_t kContentData_FileName = 0x108;
constexpr size_t kFileNameLength = 42;

// what the user data root keeps marked for deletion, a path relative to it
// per line
constexpr const char* kPendingFile = "pending_deletes.txt";

std::mutex g_mutex;
std::string g_file_name;  // the mounted song cache's, or empty
uint32_t g_content_type = 0;

std::string Hex(uint32_t value) {
    char text[9];
    std::snprintf(text, sizeof(text), "%08X", value);
    return text;
}

void KeepCopies(const std::string& title, const std::string& type, const std::string& file_name) {
    for (const auto& copy : BackUpCaches(band3::sdk::UserRoot(), title, type, file_name))
        REXLOG_INFO("Song cache: kept a copy at {}", rex::string::PathToUTF8(copy));
}

}

bool RequestDelete() {
    std::string file_name;
    uint32_t content_type;
    {
        std::lock_guard lock(g_mutex);
        file_name = g_file_name;
        content_type = g_content_type;
    }
    if (file_name.empty()) {
        REXLOG_WARN("Song cache: the game hasn't mounted one, so there's none to delete");
        return false;
    }
    auto* kernel = band3::sdk::Runtime();
    if (!kernel) return false;

    // <user data root>/<profile XUID>/<title ID>/<content type>/<file name>, and
    // its header in .../<title ID>/Headers/<content type>/<file name>.header,
    // as the SDK keeps content; whichever profile folders have it
    const std::filesystem::path root = band3::sdk::UserRoot();
    const std::string title = Hex(kernel->GetTitleID());
    const std::string type = Hex(content_type);
    std::vector<std::filesystem::path> found;
    std::error_code ec;
    for (const auto& profile : std::filesystem::directory_iterator(root, ec)) {
        if (!profile.is_directory(ec)) continue;
        const std::filesystem::path title_dir = profile.path() / title;
        const std::filesystem::path package = title_dir / type / file_name;
        if (!std::filesystem::is_directory(package, ec)) continue;
        found.push_back(std::filesystem::relative(package, root, ec));
        // and its copy, so a cache deleted on purpose isn't put back from it
        const std::filesystem::path backup =
            BackupPath(root, profile.path().filename(), title, type, file_name);
        if (std::filesystem::exists(backup, ec)) {
            found.push_back(std::filesystem::relative(backup, root, ec));
        }
        const std::filesystem::path header =
            title_dir / "Headers" / type / (file_name + ".header");
        if (std::filesystem::exists(header, ec)) {
            found.push_back(std::filesystem::relative(header, root, ec));
        }
    }
    if (found.empty()) {
        REXLOG_WARN("Song cache: couldn't find {} under {}", file_name, root.string());
        return false;
    }

    std::ofstream pending(root / kPendingFile, std::ios::app);
    for (const auto& path : found) pending << path.generic_string() << '\n';
    if (!pending) {
        REXLOG_WARN("Song cache: couldn't write {}", (root / kPendingFile).string());
        return false;
    }
    REXLOG_INFO("Song cache: {} is deleted when band3 next starts", file_name);
    return true;
}

void DeletePending(const std::filesystem::path& user_data_root) {
    const std::filesystem::path list = user_data_root / kPendingFile;
    std::ifstream pending(list);
    if (!pending) return;
    for (std::string line; std::getline(pending, line);) {
        const std::filesystem::path path(line);
        // only what RequestDelete wrote: paths inside the user data root
        bool inside = !line.empty() && path.is_relative();
        for (const auto& part : path) inside = inside && part != "..";
        if (!inside) continue;
        std::error_code ec;
        const auto removed = std::filesystem::remove_all(user_data_root / path, ec);
        if (ec) {
            REXLOG_WARN("Song cache: couldn't delete {}: {}", line, ec.message());
        } else if (removed) {
            REXLOG_INFO("Song cache: deleted {}", line);
        }
    }
    pending.close();
    std::error_code ec;
    std::filesystem::remove(list, ec);
}

}

// CacheMgrXbox::MountAsync(CacheMgrXbox*, CacheIDXbox*, Cache**, void*)
extern "C" REX_FUNC(CacheMgrXbox__MountAsync)
{
    using namespace band3::song_cache;
    const uint32_t cache_id = ctx.r4.u32;
    std::string file_name;
    uint32_t content_type = 0;
    if (cache_id) {
        const uint32_t data = cache_id + kCacheID_ContentData;
        const char* raw = rex::memory::GuestPtr<const char*>(base, data + kContentData_FileName);
        file_name.assign(raw, strnlen(raw, kFileNameLength));
        content_type = *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, data + kContentData_Type);
    }
    // A song cache package whose cache file went, or was cut short (the
    // machine going down as the game rewrote it): the game fails to read it and
    // never writes a cache to it again, so every start would scan the whole
    // library. It gets back the copy kept of it (BackUpCaches), so the game
    // scans only what changed since, or else the empty cache a new profile
    // starts with, which the game reads, then writes the full one once it has
    // scanned. A whole cache is copied before the game first reads it here,
    // while it loads; later ones, as songs come in, by the thread that rewrites
    // it (CacheXbox::ThreadWrite), as a copy takes 40 ms of a frame.
    if (IsSongCache(file_name)) {
        if (auto* kernel = band3::sdk::Runtime()) {
            const std::string title = Hex(kernel->GetTitleID());
            const std::string type = Hex(content_type);
            const auto restored =
                RestoreMissingCaches(band3::sdk::UserRoot(), title, type, file_name);
            for (const Restored& r : restored) {
                if (r.from_backup) {
                    REXLOG_WARN("Song cache: {} was missing or cut short; put back the copy "
                                "kept of it, so the game scans only what changed since",
                                rex::string::PathToUTF8(r.cache));
                } else {
                    REXLOG_WARN("Song cache: {} was missing or cut short, with no copy kept; "
                                "wrote an empty one, so the game scans the library once and "
                                "writes it again",
                                rex::string::PathToUTF8(r.cache));
                }
            }
            bool mounted_before;
            {
                std::lock_guard lock(g_mutex);
                mounted_before = g_file_name == file_name;
            }
            if (restored.empty() && !mounted_before) KeepCopies(title, type, file_name);
        }
    }
    __imp__CacheMgrXbox__MountAsync(ctx, base);
    if (!IsSongCache(file_name)) return;
    std::lock_guard lock(g_mutex);
    g_file_name = file_name;
    g_content_type = content_type;
    REXLOG_INFO("Song cache: the game mounted {}", file_name);
}

// CacheXbox::ThreadWrite: the cache's worker writing a file into the mounted
// package (the song cache, rewritten whole). The SDK truncates the file and the
// game writes it with nothing flushing it, so a crash in the next ~30 s left it
// cut short (2026-11-27); flushed here once it's written, and copied before.
extern "C" REX_FUNC(CacheXbox__ThreadWrite)
{
    using namespace band3::song_cache;
    std::string file_name;
    uint32_t content_type = 0;
    {
        std::lock_guard lock(g_mutex);
        file_name = g_file_name;
        content_type = g_content_type;
    }
    auto* kernel = band3::sdk::Runtime();
    const bool song_cache = kernel && !file_name.empty();
    const std::string title = kernel ? Hex(kernel->GetTitleID()) : "";
    const std::string type = Hex(content_type);
    if (song_cache) KeepCopies(title, type, file_name);
    const uint32_t buffer = WriteBuffer(base, ctx.r3.u32);
    __imp__CacheXbox__ThreadWrite(ctx, base);
    FreeSaveBuffer(buffer);
    if (!song_cache) return;
    const auto start = std::chrono::steady_clock::now();
    const auto synced = SyncCaches(band3::sdk::UserRoot(), title, type, file_name);
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    for (const auto& path : synced)
        REXLOG_INFO("Song cache: the game wrote {}; flushed it to disk ({:.1f} ms)",
                    rex::string::PathToUTF8(path), ms);
}
