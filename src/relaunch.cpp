#include "relaunch.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fstream>
#include <spawn.h>
#include <thread>
#include <unistd.h>

#include "process_info.h"

// not declared by macOS's headers
extern char** environ;
#endif

#include <chrono>
#include <string>
#include <string_view>
#include <vector>
#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include "settings.h"

namespace band3::relaunch {

namespace {

constexpr std::chrono::seconds kWaitLimit{30};

bool g_relaunched = false;

#ifdef _WIN32
std::wstring Widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                        nullptr, 0);
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(),
                        len);
    return wide;
}
#endif

}

bool StartAgain(const std::vector<std::string>& extra_args, const std::filesystem::path& executable) {
#ifdef _WIN32
    // this run's own command line: GetArgs() also has the game arguments band3
    // adds itself (-lang, -define)
    std::wstring command = GetCommandLineW();
    // a run that was itself relaunched has the last one's pid: given twice, the
    // setting isn't read at all
    EraseFlag(command, L"relaunch_wait_pid");
    // the launcher was this run's; the next one starts the game
    EraseFlag(command, L"launcher");
    command += L" --relaunch_wait_pid=" + std::to_wstring(GetCurrentProcessId());
    for (const std::string& arg : extra_args) {
        const std::wstring wide = Widen(arg);
        command += wide.find(L' ') == std::wstring::npos ? L" " + wide : L" \"" + wide + L"\"";
    }

    // the same window state as this run's start: band3ctl starts tests
    // minimized without focus. Not this run's handles.
    STARTUPINFOW startup{};
    GetStartupInfoW(&startup);
    startup.cb = sizeof(startup);
    startup.lpReserved = nullptr;
    startup.lpReserved2 = nullptr;
    startup.cbReserved2 = 0;
    startup.dwFlags &= ~STARTF_USESTDHANDLES;

    // the command line's first argument stays as it was: it only names the
    // program when no executable is given
    const std::wstring application = executable.wstring();
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(application.empty() ? nullptr : application.c_str(), command.data(), nullptr,
                        nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        REXLOG_ERROR("Relaunch: couldn't start band3 again (error {})", GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    REXLOG_INFO("Relaunch: started band3 again (pid {}); this one closes",
                process.dwProcessId);
    return true;
#elif defined(__ANDROID__)
    // an app is a library in a process Android started, not a program to run
    (void)extra_args;
    (void)executable;
    REXLOG_WARN("Relaunch: Android apps can't start themselves again; close band3 and open it again");
    return false;
#else
    std::vector<std::string> args;
    for (std::string& arg : ProcessArgs()) {
        // a relaunched run's pid from last time; given twice, it isn't read
        if (IsFlag(arg, "relaunch_wait_pid")) continue;
        // the launcher was this run's; the next one starts the game
        if (IsFlag(arg, "launcher")) continue;
        args.push_back(std::move(arg));
    }
    if (args.empty()) {
        REXLOG_ERROR("Relaunch: couldn't read this run's command line");
        return false;
    }
    args.push_back("--relaunch_wait_pid=" + std::to_string(getpid()));
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    for (std::string& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);

    // posix_spawn, not fork, which the kernel refuses late in a long session
    // (see child_process.cpp); on Linux /proc/self is the child's own, still
    // band3, wherever it has moved to
#ifdef __APPLE__
    const std::string program = (executable.empty() ? ProcessExecutable() : executable).string();
#else
    const std::string program = executable.empty() ? std::string("/proc/self/exe") : executable.string();
#endif
    pid_t child = 0;
    if (const int e = posix_spawn(&child, program.c_str(), nullptr, nullptr, argv.data(), environ);
        e != 0) {
        REXLOG_ERROR("Relaunch: couldn't start band3 again (errno {})", e);
        return false;
    }
    REXLOG_INFO("Relaunch: started band3 again (pid {}); this one closes", child);
    return true;
#endif
}

void WaitForPrevious() {
    const int32_t pid = REXCVAR_GET(relaunch_wait_pid);
    if (pid <= 0) return;
    g_relaunched = true;
    REXLOG_INFO("Relaunch: waiting for the previous band3 (pid {}) to close", pid);
    bool closed = true;
#ifdef _WIN32
    if (HANDLE previous = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid))) {
        closed = WaitForSingleObject(
                     previous, static_cast<DWORD>(
                                   std::chrono::milliseconds(kWaitLimit).count())) ==
                 WAIT_OBJECT_0;
        CloseHandle(previous);
    }
#else
    const auto end = std::chrono::steady_clock::now() + kWaitLimit;
    while (kill(pid, 0) == 0 || errno != ESRCH) {
        if (std::chrono::steady_clock::now() >= end) {
            closed = false;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
#endif
    if (!closed) REXLOG_WARN("Relaunch: the previous band3 is still running; starting anyway");
    rex::cvar::SetFlagByName("relaunch_wait_pid", "0");
}

bool WasRelaunched() { return g_relaunched; }

}
