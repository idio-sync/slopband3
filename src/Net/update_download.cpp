#include "update_download.h"

#include <system_error>
#include "update_apply.h"
#include "web_client.h"

namespace band3::update {

std::string Download(const Asset& asset, const std::filesystem::path& root, const DownloadProgress& progress,
                     const std::atomic<bool>* cancel) {
    namespace fs = std::filesystem;
    if (asset.url.empty() || asset.size <= 0 || asset.sha256.size() != 64) return "the release lists no zip to check";
    std::error_code ec;
    fs::create_directories(PathIn(root, "update"), ec);
    if (ec) return "couldn't make band3's update folder: " + ec.message();
    return DownloadFile(asset, PathIn(root, "update/download.zip"), progress, cancel);
}

std::string DownloadFile(const Asset& asset, const std::filesystem::path& file, const DownloadProgress& progress,
                         const std::atomic<bool>* cancel) {
    namespace fs = std::filesystem;
    fs::path part = file;
    part += ".part";
    std::error_code ec;
    fs::remove(file, ec);
    fs::remove(part, ec);

    bool stopped = false;
    web::DownloadHooks hooks;
    hooks.progress = [&](int64_t received, int64_t total) {
        if ((cancel && cancel->load()) || (progress && !progress(received, total > 0 ? total : asset.size))) {
            stopped = true;
            return false;
        }
        return true;
    };
    const std::string error = web::Download(asset.url, part, hooks, asset.size);
    if (!error.empty()) {
        fs::remove(part, ec);
        return stopped ? "the download was cancelled" : error;
    }
    return FinishFile(part, file, asset);
}

}
