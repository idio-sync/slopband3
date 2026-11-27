// Downloads, verifies, and unpacks the pinned Python runtime for Content Import
// over HTTPS using band3's web_client.h. Game/launcher build only (unit tests
// test verification and unpacking directly via content_import_runtime.h).

#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include "content_import_runtime.h"

namespace band3::content_import {

// Bytes received of total; returning false cancels the download.
using RuntimeDownloadProgress = std::function<bool(int64_t received, int64_t total)>;

// Ensures the pinned runtime for the current platform is installed under
// <user data>/runtime/python-<lock hash>/. If already present, returns
// immediately with `out_python` populated. Otherwise downloads, verifies
// size + SHA-256, unpacks, prunes old runtimes, and populates `out_python`.
// Blocks; run on a worker thread. Returns "" on success or a plain error.
std::string EnsurePinnedRuntime(const std::filesystem::path& user_data,
                                std::filesystem::path* out_python,
                                const RuntimeDownloadProgress& progress = {},
                                const std::atomic<bool>* cancel = nullptr);

}  // namespace band3::content_import
