#include "archive_parts.h"

#include <algorithm>
#include <mutex>
#include <optional>
#include <system_error>

#include "src/Content/ark_archive.h"

namespace band3::content {

namespace fs = std::filesystem;

namespace {

using Parts = std::vector<ArkArchive::Part>;

std::optional<Parts> HeaderParts(const std::shared_ptr<const GameSource>& files, std::string_view header,
                                 const fs::path& on_disk) {
    struct Kept {
        fs::path file;
        std::string header;
        uintmax_t size = 0;
        fs::file_time_type stamp;
        std::optional<Parts> parts;
    };
    static std::mutex mutex;
    static std::vector<Kept> kept;
    std::error_code ec;
    const uintmax_t size = fs::file_size(on_disk, ec);
    if (ec) return std::nullopt;
    const fs::file_time_type stamp = fs::last_write_time(on_disk, ec);
    if (ec) return std::nullopt;
    std::lock_guard lock(mutex);
    auto it = std::find_if(kept.begin(), kept.end(),
                           [&](const Kept& k) { return k.file == on_disk && k.header == header; });
    if (it != kept.end() && it->size == size && it->stamp == stamp) return it->parts;
    std::string error;
    std::optional<Parts> parts;
    if (const auto ark = ArkArchive::Open(files, header, error)) parts = ark->Parts();
    if (it == kept.end()) it = kept.insert(kept.end(), Kept{on_disk, std::string(header)});
    it->size = size;
    it->stamp = stamp;
    it->parts = parts;
    return parts;
}

}  // namespace

std::vector<std::string> BadArchiveParts(const std::shared_ptr<const GameSource>& files, std::string_view header,
                                         const fs::path& on_disk) {
    std::vector<std::string> bad;
    const auto parts = HeaderParts(files, header, on_disk);
    if (!parts) return bad;
    const std::string folder(header.substr(0, header.find_last_of("/\\") + 1));
    for (const auto& part : *parts) {
        const auto file = files->Stat(folder + part.name);
        if (!file || file->directory) {
            bad.push_back(part.name + " (missing)");
        } else if (!file->complete || file->size < part.size) {
            bad.push_back(part.name + " (cut short)");
        }
    }
    return bad;
}

}  // namespace band3::content
