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

    const fs::path archive_part = root / (artifact->name + ".part");
    fs::remove(archive_part, ec);

    bool stopped = false;
    band3::web::DownloadHooks hooks;
    hooks.progress = [&](int64_t received, int64_t total) {
        if ((cancel && cancel->load()) ||
            (progress && !progress(received, total > 0 ? total : int64_t(artifact->size)))) {
            stopped = true;
            return false;
        }
        return true;
    };

    const std::string dl_err =
        band3::web::Download(artifact->url, archive_part, hooks, int64_t(artifact->size));
    if (!dl_err.empty()) {
        fs::remove(archive_part, ec);
        return stopped ? "Runtime download cancelled" : "Could not download Python runtime: " + dl_err;
    }

    const std::string install_err = InstallRuntimeFromArchive(archive_part, user_data, *artifact);
    fs::remove(archive_part, ec);
    if (!install_err.empty()) return install_err;

    const auto installed = FindInstalledPython(user_data, *artifact);
    if (!installed) return "Python runtime unpacked but executable was not found";
    if (out_python) *out_python = *installed;
    return {};
}

}  // namespace band3::content_import
