#include "update_startup.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <cstdlib>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/platform/file.h>
#include <rex/string/text.h>
#include "src/relaunch.h"
#include "src/settings.h"
#include "update_apply.h"
#include "update_check.h"
#include "update_notice.h"

namespace band3::update {

namespace {

#ifdef _WIN32
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

// update/instance.lock, held shared for as long as band3 runs: OnlyBand3Here
// tries for it alone. The handle isn't inherited by anything band3 starts, so
// a child (the Linux adapter watcher, yt-dlp) doesn't count as a band3.
struct InstanceLock {
    std::mutex mutex;
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
#else
    int file = -1;
#endif
    bool held = false;
};

InstanceLock& Lock() {
    static InstanceLock* lock = new InstanceLock;
    return *lock;
}

#ifdef _WIN32
bool LockRange(HANDLE file, DWORD flags) {
    OVERLAPPED at{};
    return LockFileEx(file, flags, 0, 1, 0, &at) != 0;
}
void UnlockRange(HANDLE file) {
    OVERLAPPED at{};
    UnlockFileEx(file, 0, 1, 0, &at);
}
#endif

// a nightly's lock; other builds never update, so they don't make update/
void HoldInstanceLock(const std::filesystem::path& root) {
    if (!Checks()) return;
    InstanceLock& lock = Lock();
    std::lock_guard guard(lock.mutex);
    if (lock.held) return;
    std::error_code ec;
    std::filesystem::create_directories(PathIn(root, "update"), ec);
    const std::filesystem::path path = PathIn(root, "update/instance.lock");
#ifdef _WIN32
    lock.file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    // waits only while another band3's OnlyBand3Here has it for a moment
    lock.held = lock.file != INVALID_HANDLE_VALUE && LockRange(lock.file, 0);
#else
    lock.file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    lock.held = lock.file >= 0 && flock(lock.file, LOCK_SH) == 0;
#endif
    if (!lock.held) REXLOG_WARN("Update: couldn't lock {}, so other band3s here can't be told apart",
                                rex::string::PathToUTF8(path));
}

std::string ReadRunningName() {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (length == 0 || length >= path.size()) return "";
    path.resize(length);
    return rex::string::PathToUTF8(std::filesystem::path(path).filename());
#else
    std::error_code ec;
    const std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : path.filename().string();
#endif
}

}

const std::filesystem::path& InstallFolder() {
    static const std::filesystem::path folder = rex::platform::GetExecutableFolder();
    return folder;
}

const std::string& RunningExecutableName() {
    static const std::string name = ReadRunningName();
    return name;
}

bool NamedRight() { return IsExecutableName(RunningExecutableName(), ExecutableName(), kWindows); }

bool OnlyBand3Here() {
    InstanceLock& lock = Lock();
    std::lock_guard guard(lock.mutex);
    if (!lock.held) return true;
#ifdef _WIN32
    // a shared lock can't become exclusive in place: let go of it, try for
    // the exclusive one, then take the shared one back
    UnlockRange(lock.file);
    const bool alone = LockRange(lock.file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY);
    if (alone) UnlockRange(lock.file);
    lock.held = LockRange(lock.file, 0);
#else
    const bool alone = flock(lock.file, LOCK_EX | LOCK_NB) == 0;
    // back to shared (a failed try may have let go of it)
    lock.held = flock(lock.file, LOCK_SH) == 0;
#endif
    return alone;
}

void RecoverAtStart() {
    const std::filesystem::path& root = InstallFolder();
    // read before anything moves the executable
    RunningExecutableName();
    HoldInstanceLock(root);
    const Recovery recovery = RecoverIfInterrupted(root);
    if (!recovery.error.empty()) {
        // swap.toml stays, so the next start tries again; until then the
        // launcher shows with Play refused (SwapUnfinished), saying what to do
        REXLOG_ERROR("Update: an update was cut off partway, and undoing it failed: {}", recovery.error);
        if (!WriteNotice(root, UnrecoveredNotice())) {
            REXLOG_WARN("Update: couldn't write the notice for the launcher");
        }
        return;
    }
    if (!recovery.recovered) {
        if (const std::string error = CleanUpAfterStart(root); !error.empty()) {
            REXLOG_WARN("Update: couldn't clear what the last update left: {}", error);
        }
        return;
    }
    REXLOG_WARN("Update: the last update was cut off partway and has been undone; band3 is back on {}",
                recovery.commit.empty() ? std::string("the build before it") : recovery.commit);
    if (!WriteNotice(root, RecoveredNotice(recovery.commit))) {
        REXLOG_WARN("Update: couldn't write the notice for the launcher");
    }
    if (!recovery.restart_needed) return;
    // this process is the new build, which isn't in place any more: the old
    // one starts instead, on the launcher (unless under the harness), where
    // the notice says what happened
    std::vector<std::string> extra;
    if (REXCVAR_GET(test_port) == 0) extra.push_back("--launcher=true");
    if (!relaunch::StartAgain(extra, root / ExecutableName())) {
        REXLOG_ERROR("Update: couldn't start the build that's back in place; this one carries on");
        return;
    }
    rex::log::Flush();
    std::quick_exit(0);
}

bool StartInstalled() {
    return relaunch::StartAgain({"--launcher=true"}, InstallFolder() / ExecutableName());
}

}
