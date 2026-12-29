#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include "update_download.h"

// Downloading Title Update 5's three files, zipped, from archive.org. Only when
// the player asks for it. Game build only: it goes through web_client.h.

namespace band3::update {

// The one file band3 takes: its address, size and hash are built in, so one
// changed or replaced there is refused.
const Asset& Tu5Zip();

// Tu5Zip downloaded to `zip` and checked. As Download: blocks; "" when it's
// there and matches; otherwise why not, with nothing left.
std::string DownloadTu5(const std::filesystem::path& zip, const DownloadProgress& progress,
                        const std::atomic<bool>* cancel = nullptr);

}
