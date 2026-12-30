#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include "update_download.h"

// Downloading Title Update 5 from archive.org. Only when the player asks for
// it. Game build only: it goes through web_client.h.

namespace band3::update {

// The files band3 takes: their addresses, sizes and hashes are built in, so one
// changed or replaced there is refused. The update as an Xbox 360 downloads
// it, zipped, for a copy with the original disc's default.xex
// (src/Content/tu5_xex.h):
const Asset& Tu5Package();
// and its three files, zipped, for any copy
const Asset& Tu5Zip();

// either downloaded to `zip` and checked. As Download: blocks; "" when it's
// there and matches; otherwise why not, with nothing left.
std::string DownloadTu5Package(const std::filesystem::path& zip, const DownloadProgress& progress,
                               const std::atomic<bool>* cancel = nullptr);
std::string DownloadTu5(const std::filesystem::path& zip, const DownloadProgress& progress,
                        const std::atomic<bool>* cancel = nullptr);

}
