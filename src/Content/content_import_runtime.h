// Pinned Python runtime management and child-process runner bridge for Content
// Import (pure C++ + child_process + zip_reader + sha256; no HTTP client or
// ReXGlue SDK, so every piece runs in band3_tests).
//
// Actual HTTPS downloading lives in content_import_fetch.{h,cpp} alongside
// band3's web_client.h.

#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include "content_import.h"

namespace band3::content_import {

struct RuntimeWheel {
    std::string name;
    std::string url;
    std::string sha256;          // 64 lowercase hex digits
    uint64_t size = 0;           // exact byte size
};

struct RuntimeArtifact {
    std::string platform;        // "win-amd64" or "linux-amd64"
    std::string python_version;  // e.g. "3.11.9"
    std::string archive_kind;    // "zip" or "tar.gz"
    std::string name;            // archive filename
    std::string source;          // human-readable host(s) for the consent box
    std::string url;
    std::string sha256;          // 64 lowercase hex digits
    uint64_t size = 0;           // exact byte size of the Python archive
    std::string python_rel;      // relative path to python binary inside unpacked dir
    std::vector<RuntimeWheel> wheels;
    std::string lock_hash;       // 12-char hash identifying this platform's runtime + wheels

    uint64_t TotalDownloadBytes() const {
        uint64_t total = size;
        for (const auto& w : wheels) total += w.size;
        return total;
    }
};

// Pinned runtime lock matching tools/content_import/runtime_lock.json.
std::optional<RuntimeArtifact> PinnedRuntimeForPlatform(std::string_view platform);
std::optional<RuntimeArtifact> PinnedRuntimeForCurrentPlatform();

// Runtime directories under <user data>/runtime/
std::filesystem::path RuntimeRoot(const std::filesystem::path& user_data);
std::filesystem::path RuntimeFolder(const std::filesystem::path& user_data,
                                    std::string_view lock_hash);

// Returns the python executable path if the pinned runtime for `artifact` is
// already unpacked and marked ready; nullopt if it needs to be downloaded.
std::optional<std::filesystem::path> FindInstalledPython(const std::filesystem::path& user_data,
                                                         const RuntimeArtifact& artifact);

// Removes any other `python-*` runtime folders under <user data>/runtime/ that
// don't match `keep_lock_hash`. Returns count of removed folders.
size_t PruneOldRuntimes(const std::filesystem::path& user_data, std::string_view keep_lock_hash);

// Locates the directory containing `content_import/__init__.py`. Checks
// `exe_dir` first (packaged release: <band3>/content_import/), then walks up
// parent folders looking for `tools/content_import/__init__.py` (dev builds).
std::optional<std::filesystem::path> FindScriptsParent(const std::filesystem::path& exe_dir);

// Verifies `archive_path` against exact byte size (when expected_size > 0) and
// SHA-256 hex digest. Returns "" on match or an error message.
std::string VerifyArchive(const std::filesystem::path& archive_path,
                          std::string_view expected_sha256,
                          uint64_t expected_size = 0);

// Extracts a verified runtime archive (.zip via zip_reader, or .tar.gz via
// system `tar` on POSIX) plus any pinned `.whl` archives (into `site-packages/`)
// into a staging dir, verifies `python_rel` exists, writes `.ready`, and swaps
// atomically into `RuntimeFolder(user_data, artifact.lock_hash)`.
// `wheel_paths` must have the same length and order as `artifact.wheels`.
// Returns "" on success or an error message.
std::string InstallRuntimeFromArchive(const std::filesystem::path& archive_path,
                                      const std::filesystem::path& user_data,
                                      const RuntimeArtifact& artifact,
                                      const std::vector<std::filesystem::path>& wheel_paths = {});

// Renames a folder just unpacked. Windows refuses ("Access is denied") while
// anything has a file in it open, as a virus scanner has a new .exe or .dll for
// a moment, so it tries again until `patience` runs out. The last try's error.
std::error_code MoveIntoPlace(const std::filesystem::path& from, const std::filesystem::path& to,
                              std::chrono::milliseconds patience = std::chrono::seconds(10));

// Builds isolated-mode arguments (`python -I -c ... <scripts_parent> <args...>`)
// so both Windows embeddable Python (regardless of `._pth`) and Linux standalone
// Python import `content_import` cleanly without reading user env/site-packages.
std::vector<std::string> BuildRunnerArgs(const std::filesystem::path& scripts_parent,
                                         const std::vector<std::string>& subcommand_args);

// Log path for an import run: <user data>/logs/import_<game>_<stamp>.log
std::filesystem::path ImportLogPath(const std::filesystem::path& user_data,
                                    std::string_view game,
                                    std::string_view stamp);

struct RunnerResult {
    bool started = false;
    bool cancelled = false;
    int exit_code = -1;
    std::string error;  // startup error or final protocol error
    std::optional<RunnerEvent> last_event;
    std::optional<RunnerEvent> done_event;
    std::optional<RunnerEvent> identify_event;
    std::filesystem::path log_path;
};

struct RunnerCall {
    std::filesystem::path python_exe;
    std::filesystem::path scripts_parent;
    std::vector<std::string> args;       // e.g. {"identify", path} or {"build", "--copy", ...}
    std::filesystem::path log_path;      // optional; when non-empty, all child lines are logged here
    bool below_normal_priority = false;  // true when running in game
    // ended with band3 (child_process.h's end_with_parent): for a run band3
    // starts by itself, which no one is watching
    bool end_with_parent = false;
    std::function<void(const RunnerEvent&)> on_event;
    const std::atomic<bool>* cancel = nullptr;
};

// Executes the Python runner with `RunProcess`, streaming every line to
// `log_path` (if set) and forwarding parsed `@@IMPORT ` events to `on_event`.
RunnerResult RunImportCommand(const RunnerCall& call);

}  // namespace band3::content_import
