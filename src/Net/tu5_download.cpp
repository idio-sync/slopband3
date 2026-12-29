#include "tu5_download.h"

namespace band3::update {

const Asset& Tu5Zip() {
    static const Asset asset{
        .name = "RB3 TU5.zip",
        .url = "https://archive.org/download/rb-3-tu-5/RB3%20TU5.zip",
        .sha256 = "53cbd937eea314005db4b1104facf7dc66a339337771c73c0cbec15a5adddc6b",
        .size = 17348917,
    };
    return asset;
}

std::string DownloadTu5(const std::filesystem::path& zip, const DownloadProgress& progress,
                        const std::atomic<bool>* cancel) {
    std::error_code ec;
    std::filesystem::create_directories(zip.parent_path(), ec);
    if (ec) return "couldn't make band3's folder for game versions: " + ec.message();
    return DownloadFile(Tu5Zip(), zip, progress, cancel);
}

}
