#include "song_cache_files.h"
#include <array>
#include <fstream>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace band3::song_cache {

namespace {

namespace fs = std::filesystem;

// the song cache the game writes for a new profile: format 13, no songs
constexpr std::array<char, kEmptyCacheBytes> kEmptyCache = {0x0d};

// each profile folder's package `file_name` (a folder), as the SDK keeps
// content: <root>/<profile XUID>/<title ID>/<content type>/<file name>; the
// cache is the file of the package's name inside it
template <typename F>
void ForEachPackage(const fs::path& root, std::string_view title_id,
                    std::string_view content_type, std::string_view file_name, F&& f) {
    std::error_code ec;
    for (const auto& profile : fs::directory_iterator(root, ec)) {
        if (!profile.is_directory(ec)) continue;
        const fs::path package =
            profile.path() / fs::path(title_id) / fs::path(content_type) / fs::path(file_name);
        if (!fs::is_directory(package, ec)) continue;
        f(profile.path().filename(), package, package / fs::path(file_name));
    }
}

// a regular file's size; 0 if it's missing or can't be read
std::uintmax_t SizeOf(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return 0;
    const auto size = fs::file_size(file, ec);
    return ec ? 0 : size;
}

// Flushes a file (or, on POSIX, a folder, so a rename in it is kept) to disk
bool Sync(const fs::path& path, bool folder) {
#ifdef _WIN32
    if (folder) return true;  // NTFS logs the rename itself
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    return ok;
#else
    const int fd = ::open(path.c_str(), (folder ? O_DIRECTORY : 0) | O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

// Writes `to` from `bytes` (or a copy of `from`) as a whole: into a temporary
// file beside it, flushed, then renamed over it, so a crash leaves the old or
// the new file, never one cut short
bool WriteWhole(const fs::path& to, const char* bytes, size_t size, const fs::path* from) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::path tmp = to;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (from) {
            std::ifstream in(*from, std::ios::binary);
            if (!in) return false;
            out << in.rdbuf();
        } else {
            out.write(bytes, std::streamsize(size));
        }
        out.close();
        if (!out) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    // a copy must have all its source had (one that changed as it was read
    // shows up as a different size)
    if (from && SizeOf(tmp) != SizeOf(*from)) {
        fs::remove(tmp, ec);
        return false;
    }
    if (!Sync(tmp, false)) {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, to, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    Sync(to.parent_path(), true);
    return true;
}

}

bool IsSongCache(std::string_view file_name) {
    return file_name == "songcache" || file_name == "rbdxcache";
}

fs::path BackupPath(const fs::path& user_data_root, const fs::path& profile_dir,
                    std::string_view title_id, std::string_view content_type,
                    std::string_view file_name) {
    return user_data_root / "song_cache_backup" / profile_dir / fs::path(title_id) /
           fs::path(content_type) / fs::path(file_name);
}

std::vector<Restored> RestoreMissingCaches(const fs::path& user_data_root,
                                           std::string_view title_id,
                                           std::string_view content_type,
                                           std::string_view file_name) {
    std::vector<Restored> written;
    ForEachPackage(user_data_root, title_id, content_type, file_name,
                   [&](const fs::path& profile, const fs::path&, const fs::path& cache) {
                       std::error_code ec;
                       const bool exists = fs::exists(cache, ec);
                       if (ec) return;
                       if (exists && SizeOf(cache) >= kEmptyCacheBytes) return;
                       const fs::path backup =
                           BackupPath(user_data_root, profile, title_id, content_type, file_name);
                       if (SizeOf(backup) > kEmptyCacheBytes &&
                           WriteWhole(cache, nullptr, 0, &backup)) {
                           written.push_back({cache, true});
                       } else if (WriteWhole(cache, kEmptyCache.data(), kEmptyCache.size(),
                                             nullptr)) {
                           written.push_back({cache, false});
                       }
                   });
    return written;
}

std::vector<fs::path> BackUpCaches(const fs::path& user_data_root, std::string_view title_id,
                                   std::string_view content_type, std::string_view file_name) {
    std::vector<fs::path> written;
    ForEachPackage(user_data_root, title_id, content_type, file_name,
                   [&](const fs::path& profile, const fs::path&, const fs::path& cache) {
                       const auto size = SizeOf(cache);
                       if (size <= kEmptyCacheBytes) return;
                       const fs::path backup =
                           BackupPath(user_data_root, profile, title_id, content_type, file_name);
                       std::error_code ec, ec2;
                       if (SizeOf(backup) == size &&
                           fs::last_write_time(backup, ec) >= fs::last_write_time(cache, ec2) &&
                           !ec && !ec2)
                           return;
                       if (WriteWhole(backup, nullptr, 0, &cache)) written.push_back(backup);
                   });
    return written;
}

std::vector<fs::path> SyncCaches(const fs::path& user_data_root, std::string_view title_id,
                                 std::string_view content_type, std::string_view file_name) {
    std::vector<fs::path> synced;
    ForEachPackage(user_data_root, title_id, content_type, file_name,
                   [&](const fs::path&, const fs::path& package, const fs::path& cache) {
                       if (SizeOf(cache) && Sync(cache, false)) {
                           Sync(package, true);
                           synced.push_back(cache);
                       }
                   });
    return synced;
}

}
