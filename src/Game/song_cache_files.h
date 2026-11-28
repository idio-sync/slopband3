#pragma once
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

// The song cache's files in the user data root, apart from the SDK so the unit
// tests can check them (tests/song_cache_files_test.cpp).
//
// The game rewrites its cache in place: the SDK truncates the file, then the
// game writes it (4.5 MB for 4,232 songs). Nothing flushed it, so Linux held
// the new bytes up to 30 s (vm.dirty_expire_centisecs) while the truncation
// was already on disk. On 2026-11-27 the Deck froze 29 s after a rewrite and
// left the cache 0 bytes; the game can't read that and never writes it again,
// so every start scanned the whole library (5 to 7 minutes). So the cache is
// flushed once the game has written it (SyncCaches), a copy of a whole one is
// kept outside the SDK's content (BackUpCaches), and a cache found missing or
// cut short is put back from that copy, or else given the empty one a new
// profile starts with (RestoreMissingCaches).

namespace band3::song_cache {

// songcache, or Rock Band 3 Deluxe's rbdxcache
bool IsSongCache(std::string_view file_name);

// the empty cache's size; a smaller file is cut short, a larger one has songs
inline constexpr std::uintmax_t kEmptyCacheBytes = 32;

// where a profile's cache is kept a copy of:
// <root>/song_cache_backup/<profile>/<title ID>/<content type>/<file name>
std::filesystem::path BackupPath(const std::filesystem::path& user_data_root,
                                 const std::filesystem::path& profile_dir,
                                 std::string_view title_id, std::string_view content_type,
                                 std::string_view file_name);

struct Restored {
    std::filesystem::path cache;
    bool from_backup = false;  // else the empty cache
};

// In every profile folder under `user_data_root` whose package `file_name` of
// `content_type` (8 hex digits, as the SDK names its folders) has no cache file,
// or one cut short (smaller than kEmptyCacheBytes): puts back the profile's
// copy (BackUpCaches) if it has songs, else writes the empty cache. Reading
// the copy, the game scans only what changed since; reading the empty one, it
// scans the library once and writes the full cache. Each is written to a
// temporary file, flushed and renamed over, so a crash leaves the old or the
// new one. Returns what it wrote.
std::vector<Restored> RestoreMissingCaches(const std::filesystem::path& user_data_root,
                                           std::string_view title_id,
                                           std::string_view content_type,
                                           std::string_view file_name);

// Copies each profile's cache with songs (larger than kEmptyCacheBytes) to its
// BackupPath, unless the copy there is already the same size and no older;
// written as RestoreMissingCaches writes. Returns the copies it made.
std::vector<std::filesystem::path> BackUpCaches(const std::filesystem::path& user_data_root,
                                                std::string_view title_id,
                                                std::string_view content_type,
                                                std::string_view file_name);

// Flushes each profile's cache file to disk (fsync; FlushFileBuffers on
// Windows). Returns the files it flushed.
std::vector<std::filesystem::path> SyncCaches(const std::filesystem::path& user_data_root,
                                              std::string_view title_id,
                                              std::string_view content_type,
                                              std::string_view file_name);

}
