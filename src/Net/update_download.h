#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include "update_install.h"

// Downloading a nightly's zip for an update (update_apply.h unpacks and
// installs it). Game build only: it goes through web_client.h.

namespace band3::update {

// how far a download is: bytes received of `total` (the asset's size when the
// reply doesn't say); false stops it
using DownloadProgress = std::function<bool(int64_t received, int64_t total)>;

// `asset` downloaded to root/update/download.zip.part, checked against its
// size and SHA-256 (FinishDownload), then renamed to update/download.zip.
// Blocks, so it's for a thread of its own. Stopped when `progress` returns
// false or `cancel` (when given) becomes true. "" when update/download.zip is
// there and matches; otherwise why not, with neither file left.
std::string Download(const Asset& asset, const std::filesystem::path& root, const DownloadProgress& progress,
                     const std::atomic<bool>* cancel = nullptr);

// the same for any file: to `file` with .part after its name, checked, then
// renamed to `file`, whose folder must be there
std::string DownloadFile(const Asset& asset, const std::filesystem::path& file, const DownloadProgress& progress,
                         const std::atomic<bool>* cancel = nullptr);

}
