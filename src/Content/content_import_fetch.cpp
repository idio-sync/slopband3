#include "content_import_fetch.h"

#include <system_error>
#include "src/Net/web_client.h"

namespace band3::content_import {

namespace fs = std::filesystem;

std::string EnsurePinnedRuntime(const fs::path& user_data,
                                fs::path* out_python,
                                const RuntimeDownloadProgress& progress,
                                const std::atomic<bool>* cancel) {
    const auto artifact = PinnedRuntimeForCurrentPlatform();
    if (!artifact) return "Content Import does not have a pinned Python runtime for this platform";

    if (const auto installed = FindInstalledPython(user_data, *artifact)) {
        if (out_python) *out_python = *installed;
        return {};
    }

    std::error_code ec;
    const fs::path root = RuntimeRoot(user_data);
    fs::create_directories(root, ec);
    if (ec) return "Could not create runtime folder: " + ec.message();

    const int64_t grand_total = int64_t(artifact->TotalDownloadBytes());
    int64_t completed_bytes = 0;
    std::vector<fs::path> temp_files;
    auto cleanup = [&]() {
        for (const auto& p : temp_files) {
            std::error_code rm_ec;
            fs::remove(p, rm_ec);
        }
    };

    auto download_one = [&](const std::string& name, const std::string& url, uint64_t expected_size,
                            fs::path* out_path) -> std::string {
        const fs::path part = root / (name + ".part");
        fs::remove(part, ec);
        temp_files.push_back(part);

        bool stopped = false;
        band3::web::DownloadHooks hooks;
        hooks.progress = [&](int64_t received, int64_t /*total*/) {
            if ((cancel && cancel->load()) ||
                (progress && !progress(completed_bytes + received, grand_total))) {
                stopped = true;
                return false;
            }
            return true;
        };

        const std::string dl_err = band3::web::Download(url, part, hooks, int64_t(expected_size));
        if (!dl_err.empty()) {
            return stopped ? "Runtime download cancelled"
                           : "Could not download " + name + ": " + dl_err;
        }
        completed_bytes += int64_t(expected_size);
        *out_path = part;
        return {};
    };

    fs::path archive_part;
    if (const std::string err =
            download_one(artifact->name, artifact->url, artifact->size, &archive_part);
        !err.empty()) {
        cleanup();
        return err;
    }

    std::vector<fs::path> wheel_parts;
    wheel_parts.reserve(artifact->wheels.size());
    for (const auto& w : artifact->wheels) {
        fs::path w_part;
        if (const std::string err = download_one(w.name, w.url, w.size, &w_part); !err.empty()) {
            cleanup();
            return err;
        }
        wheel_parts.push_back(std::move(w_part));
    }

    const std::string install_err =
        InstallRuntimeFromArchive(archive_part, user_data, *artifact, wheel_parts);
    cleanup();
    if (!install_err.empty()) return install_err;

    const auto installed = FindInstalledPython(user_data, *artifact);
    if (!installed) return "Python runtime unpacked but executable was not found";
    if (out_python) *out_python = *installed;
    return {};
}

}  // namespace band3::content_import
