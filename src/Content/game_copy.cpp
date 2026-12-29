#include "game_copy.h"

#include <map>
#include <mutex>
#include <system_error>
#include <utility>

#include "src/Content/disc_image.h"

namespace band3::content {

namespace fs = std::filesystem;

namespace {

struct Kept {
    uintmax_t size = 0;
    fs::file_time_type stamp;
    GameCopy copy;
};

std::mutex g_mutex;
// disc images by their file, and the Games on Demand package each folder holds
std::map<fs::path, Kept> g_images;
std::map<fs::path, fs::path> g_packages;

GameCopy None(const fs::path& path, std::string error = {}) {
    return {CopyKind::kNone, path, FolderSource({}), std::move(error)};
}

GameCopy Image(const fs::path& file) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    if (ec) return None(file, "can't be read");
    const fs::file_time_type stamp = fs::last_write_time(file, ec);
    if (ec) return None(file, "can't be read");
    std::lock_guard lock(g_mutex);
    const auto it = g_images.find(file);
    if (it != g_images.end() && it->second.size == size && it->second.stamp == stamp) return it->second.copy;
    GameCopy copy;
    if (auto files = OpenDiscImage(file, &copy.error)) {
        copy.kind = ReadGodHeader(file) ? CopyKind::kGamesOnDemand : CopyKind::kDiscImage;
        copy.file = file;
        copy.files = std::move(files);
    } else {
        copy = None(file, std::move(copy.error));
    }
    g_images[file] = {size, stamp, copy};
    return copy;
}

// the package a folder holds, looked for again only once it's gone
fs::path PackageIn(const fs::path& folder) {
    std::error_code ec;
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_packages.find(folder);
        if (it != g_packages.end() && fs::is_regular_file(it->second, ec)) return it->second;
    }
    const fs::path package = FindGodPackage(folder, kRockBand3Title);
    std::lock_guard lock(g_mutex);
    if (package.empty()) {
        g_packages.erase(folder);
    } else {
        g_packages[folder] = package;
    }
    return package;
}

}  // namespace

GameCopy OpenGameCopy(const fs::path& path) {
    if (path.empty()) return None(path);
    std::error_code ec;
    const fs::file_status status = fs::status(path, ec);
    if (fs::is_regular_file(status)) return Image(path);
    if (!fs::is_directory(status)) return None(path);
    auto files = FolderSource(path);
    if (!files->HasFile("gen/main_xbox.hdr") && !files->HasFile("default.xex")) {
        if (const fs::path package = PackageIn(path); !package.empty()) return Image(package);
    }
    return {CopyKind::kFolder, path, std::move(files), {}};
}

std::shared_ptr<const GameSource> GameDataFiles(const fs::path& path) {
    GameCopy copy = OpenGameCopy(path);
    if (copy.kind != CopyKind::kDiscImage && copy.kind != CopyKind::kGamesOnDemand) return nullptr;
    return std::move(copy.files);
}

}  // namespace band3::content
