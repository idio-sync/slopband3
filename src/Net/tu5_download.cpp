#include "tu5_download.h"

namespace band3::update {

namespace {

std::string DownloadTo(const Asset& asset, const std::filesystem::path& zip, const DownloadProgress& progress,
                       const std::atomic<bool>* cancel) {
    std::error_code ec;
    std::filesystem::create_directories(zip.parent_path(), ec);
    if (ec) return "couldn't make band3's folder for game versions: " + ec.message();
    return DownloadFile(asset, zip, progress, cancel);
}

}

const Asset& Tu5Package() {
    static const Asset asset{
        .name = "RockBand345410914_TU5.zip",
        .url = "https://archive.org/download/rb3-45410914-tu-5/RockBand345410914_TU5.zip",
        .sha256 = "0fc422b22d808a0c930fca68c9b097e50a8d6c2d9fcd1d0202602d6f45135b63",
        .size = 5250915,
    };
    return asset;
}

const Asset& Tu5Zip() {
    static const Asset asset{
        .name = "RB3 TU5.zip",
        .url = "https://archive.org/download/rb-3-tu-5/RB3%20TU5.zip",
        .sha256 = "53cbd937eea314005db4b1104facf7dc66a339337771c73c0cbec15a5adddc6b",
        .size = 17348917,
    };
    return asset;
}

std::string DownloadTu5Package(const std::filesystem::path& zip, const DownloadProgress& progress,
                               const std::atomic<bool>* cancel) {
    return DownloadTo(Tu5Package(), zip, progress, cancel);
}

std::string DownloadTu5(const std::filesystem::path& zip, const DownloadProgress& progress,
                        const std::atomic<bool>* cancel) {
    return DownloadTo(Tu5Zip(), zip, progress, cancel);
}

}
