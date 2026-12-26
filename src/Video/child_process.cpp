#include "src/Video/child_process.h"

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
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

// not declared by macOS's headers
extern char** environ;
#endif

namespace band3::video {

namespace {

// splits what's read into lines, keeping a part line for the next read;
// \r\n ends one, and \r alone ends one too (progress written over itself)
class Lines {
public:
    explicit Lines(const std::function<void(std::string_view)>& on_line) : on_line_(on_line) {}
    void Add(const char* data, size_t n) {
        for (size_t i = 0; i < n; i++) {
            const char c = data[i];
            if (c == '\n' && after_cr_) {
                after_cr_ = false;
            } else if (c == '\n' || c == '\r') {
                on_line_(part_);
                part_.clear();
                after_cr_ = c == '\r';
            } else {
                part_ += c;
                after_cr_ = false;
            }
        }
    }
    void End() {
        if (!part_.empty()) on_line_(part_);
        part_.clear();
    }

private:
    const std::function<void(std::string_view)>& on_line_;
    std::string part_;
    bool after_cr_ = false;
};

#ifndef _WIN32
// this process's environment for a program it runs, with LD_PRELOAD
// without Steam's overlay (WithoutSteamOverlay), and gone if that leaves
// nothing; made before fork, as a child of a process with threads mustn't
// allocate
std::vector<std::string> ChildEnvironment() {
    std::vector<std::string> out;
    for (char** e = environ; *e; e++) {
        const std::string_view entry(*e);
        if (entry.starts_with("LD_PRELOAD=")) {
            const std::string rest = WithoutSteamOverlay(entry.substr(11));
            if (!rest.empty()) out.push_back("LD_PRELOAD=" + rest);
        } else {
            out.emplace_back(entry);
        }
    }
    return out;
}
#endif

#ifdef _WIN32
std::wstring Widen(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring wide(size_t(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), wide.data(), len);
    return wide;
}
#endif

}

std::string WithoutSteamOverlay(std::string_view ld_preload) {
    std::string out;
    while (!ld_preload.empty()) {
        const size_t end = ld_preload.find_first_of(": ");
        const std::string_view entry = ld_preload.substr(0, end);
        ld_preload.remove_prefix(end == std::string_view::npos ? ld_preload.size() : end + 1);
        if (entry.empty() || entry.ends_with("/gameoverlayrenderer.so") ||
            entry == "gameoverlayrenderer.so")
            continue;
        if (!out.empty()) out += ':';
        out += entry;
    }
    return out;
}

std::string QuoteWindowsArgument(std::string_view arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string_view::npos)
        return std::string(arg);
    std::string out = "\"";
    size_t backslashes = 0;
    for (const char c : arg) {
        if (c == '\\') {
            backslashes++;
            continue;
        }
        // backslashes before a quote are doubled, and the quote escaped
        out.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
        backslashes = 0;
        out += c;
    }
    // and before the closing quote
    out.append(backslashes * 2, '\\');
    return out + '"';
}

ProcessResult RunProcess(const std::filesystem::path& program, const std::vector<std::string>& args,
                         const std::function<void(std::string_view)>& on_line,
                         const std::atomic<bool>* cancel) {
    return RunProcess(program, args, on_line, cancel, ProcessOptions{});
}

ProcessResult RunProcess(const std::filesystem::path& program, const std::vector<std::string>& args,
                         const std::function<void(std::string_view)>& on_line,
                         const std::atomic<bool>* cancel,
                         const ProcessOptions& options) {
    ProcessResult result;
    Lines lines(on_line);
#ifdef _WIN32
    const std::u8string program_u8 = program.u8string();
    std::string command = QuoteWindowsArgument(std::string(program_u8.begin(), program_u8.end()));
    for (const std::string& arg : args) command += " " + QuoteWindowsArgument(arg);
    std::wstring wide = Widen(command);

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        result.error = "couldn't make a pipe (error " + std::to_string(GetLastError()) + ")";
        return result;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                 OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = null_in;
    startup.hStdOutput = write;
    startup.hStdError = write;
    PROCESS_INFORMATION process{};
    DWORD creation_flags = CREATE_NO_WINDOW;
    if (options.below_normal_priority) creation_flags |= BELOW_NORMAL_PRIORITY_CLASS;
    HANDLE job = nullptr;
    if (options.end_with_parent) {
        job = CreateJobObjectW(nullptr, nullptr);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
                CloseHandle(job);
                job = nullptr;
            }
        }
        // in the job before it runs anything
        if (job) creation_flags |= CREATE_SUSPENDED;
    }
    const BOOL ok = CreateProcessW(nullptr, wide.data(), nullptr, nullptr, TRUE, creation_flags,
                                   nullptr, nullptr, &startup, &process);
    const DWORD start_error = GetLastError();
    if (ok && job) {
        if (!AssignProcessToJobObject(job, process.hProcess)) {
            CloseHandle(job);
            job = nullptr;
        }
        ResumeThread(process.hThread);
    } else if (job && !ok) {
        CloseHandle(job);
        job = nullptr;
    }
    // the child has its own copies now
    CloseHandle(write);
    if (null_in != INVALID_HANDLE_VALUE) CloseHandle(null_in);
    if (!ok) {
        CloseHandle(read);
        result.error = start_error == ERROR_FILE_NOT_FOUND || start_error == ERROR_PATH_NOT_FOUND
                           ? "it isn't there"
                           : "it couldn't be started (error " + std::to_string(start_error) + ")";
        return result;
    }
    result.started = true;
    CloseHandle(process.hThread);
    char buffer[4096];
    for (;;) {
        if (cancel && cancel->load() && !result.cancelled) {
            // the programs it started too, where it has a job: yt-dlp.exe only
            // starts another process that does the work
            if (!job || !TerminateJobObject(job, 1)) TerminateProcess(process.hProcess, 1);
            result.cancelled = true;
        }
        DWORD available = 0;
        if (!PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr)) break;  // closed: it's done
        if (available == 0) {
            // ended, with all it wrote read (a program it started may still
            // hold the pipe open)
            if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) {
                if (!PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr) || available == 0)
                    break;
                continue;
            }
            Sleep(20);
            continue;
        }
        DWORD got = 0;
        if (!ReadFile(read, buffer, std::min<DWORD>(available, sizeof(buffer)), &got, nullptr) ||
            got == 0)
            break;
        lines.Add(buffer, got);
    }
    lines.End();
    CloseHandle(read);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    if (job) CloseHandle(job);
    result.exit_code = int(code);
    return result;
#else
    int pipe_fds[2];
    // both ends close on exec (the child's 1 and 2, dup2'd, stay open):
    // band3's other threads can start programs meanwhile, and one holding
    // the write end would keep this reading past the program's end
#ifdef __APPLE__
    // no pipe2: close-on-exec set just after, so a program another thread
    // starts in that moment could inherit the write end and hold this read
    // open until that program ends (rare: a few instructions' window)
    const bool piped = pipe(pipe_fds) == 0;
    if (piped) {
        fcntl(pipe_fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(pipe_fds[1], F_SETFD, FD_CLOEXEC);
    }
#else
    const bool piped = pipe2(pipe_fds, O_CLOEXEC) == 0;
#endif
    if (!piped) {
        result.error = std::string("couldn't make a pipe: ") + std::strerror(errno);
        return result;
    }
    const std::string path = program.string();
    std::vector<std::string> argv_text{path};
    argv_text.insert(argv_text.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& a : argv_text) argv.push_back(a.data());
    argv.push_back(nullptr);
    std::vector<std::string> env_text = ChildEnvironment();
    std::vector<char*> env;
    for (std::string& e : env_text) env.push_back(e.data());
    env.push_back(nullptr);
    // posix_spawn, not fork: fork copies band3's address space, and the
    // kernel refuses that (ENOMEM) once any one writable mapping is bigger
    // than RAM and swap together. The SDK never frees the stacks of guest
    // threads that end (each XAM task's, the content manager's among them),
    // and the kernel merges neighbouring ones into a single mapping, which
    // reached 54 GB in a long session on the Steam Deck: yt-dlp then
    // couldn't be started at all. glibc's posix_spawn shares the address
    // space until the exec (CLONE_VM | CLONE_VFORK), so none of it is
    // copied or counted, and it reports a failed exec as its result.
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 1);
    posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 2);
    pid_t child = 0;
    // a name without a slash is looked for on PATH
    const int e = posix_spawnp(&child, argv[0], &actions, nullptr, argv.data(), env.data());
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_fds[1]);
    if (e != 0) {
        close(pipe_fds[0]);
        result.error = e == ENOENT ? "it isn't there" : std::string("it couldn't be started: ") + std::strerror(e);
        return result;
    }
    result.started = true;
    if (options.below_normal_priority) {
        (void)setpriority(PRIO_PROCESS, child, 10);
    }
    char buffer[4096];
    int status = 0;
    bool reaped = false;
    for (;;) {
        if (cancel && cancel->load() && !result.cancelled) {
            kill(child, SIGTERM);
            result.cancelled = true;
        }
        pollfd p{pipe_fds[0], POLLIN, 0};
        const int ready = poll(&p, 1, 50);
        if (ready < 0 && errno != EINTR) break;
        if (ready == 0) {
            // ended, with all it wrote read (a program it started may still
            // hold the pipe open)
            if (waitpid(child, &status, WNOHANG) == child) {
                reaped = true;
                break;
            }
            continue;
        }
        if (ready < 0) continue;
        const ssize_t got = read(pipe_fds[0], buffer, sizeof(buffer));
        if (got <= 0) break;
        lines.Add(buffer, size_t(got));
    }
    lines.End();
    close(pipe_fds[0]);
    if (!reaped) waitpid(child, &status, 0);
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return result;
#endif
}

}
