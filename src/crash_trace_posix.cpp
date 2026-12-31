// crash_trace.cpp's reports off Windows: when a fatal signal ends band3 (a
// segmentation fault outside the guest's memory, a bus error, an illegal
// instruction, an arithmetic error, abort()) or std::terminate does, the
// stack goes to the log and to this run's report, crash-<start>-<pid>.txt in
// the logs folder beside the executable, under the same header as on Windows
// (crash_report.h), and last_crash.txt tells the next start. Frames are
// module+offset ("band3+0x1234"); tools/symbolize.py names band3's with
// addr2line against the build's executable. No minidump: the system's core
// dump, where it keeps them, has every thread.
//
// The signal handlers go in at static initialization, for crashes before the
// runtime is set up. The SDK then takes SIGSEGV and SIGILL for the guest's
// MMIO and GPU write watches, and doesn't hand on a fault its handlers pass
// by, so after that a fault reaches band3 as the last of the SDK's handlers
// (OnSdkException, from WatchGuestFaults). A stack overflow leaves no stack
// to run a handler on, so the main thread has an alternate one, which
// WatchGuestFaults has the SDK's handlers use too; the SDK's threads have
// none, so a stack overflow on one of them ends band3 without a report.

#ifndef _WIN32

#include "src/crash_trace.h"

#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <unwind.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <sys/ucontext.h>
#else
#include <link.h>
#include <sys/syscall.h>
#include <ucontext.h>
#endif

#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_stdinc.h>

#include <rex/platform/exception_handler.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"

#include "src/app_folder.h"
#include "src/build_tag.h"
#include "src/crash_report.h"
#include "src/process_info.h"
#include "src/settings.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <typeinfo>

namespace {

// This run's report file and what its header says, fixed when band3 starts
// (SetUpReportFile), so a crash only has to write.
struct ReportFile {
    std::filesystem::path folder;  // <the executable's folder>/logs; UseAppFolder's on Android
    std::filesystem::path path;
    band3::crash_report::Utc started;
    std::string exe;  // ElfExeId
    bool header_written = false;
    bool fatal_recorded = false;
};
ReportFile g_report;
std::mutex g_report_mutex;

band3::crash_report::Utc UtcNow() {
    const time_t now = time(nullptr);
    tm t{};
    gmtime_r(&now, &t);
    return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec};
}

unsigned ThreadId() {
#ifdef __APPLE__
    uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return unsigned(id);
#else
    return unsigned(syscall(SYS_gettid));
#endif
}

FILE* Open(const std::filesystem::path& path, const char* mode) {
    return std::fopen(path.c_str(), mode);
}

#ifdef __APPLE__
// the executable's LC_UUID, in hex: macOS's build id (dyld's image 0 is the
// executable)
std::string ReadExecutableUuid() {
    std::string id;
    const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(0));
    if (!header || header->magic != MH_MAGIC_64) return id;
    const auto* p = reinterpret_cast<const uint8_t*>(header + 1);
    for (uint32_t i = 0; i < header->ncmds; i++) {
        const auto* command = reinterpret_cast<const load_command*>(p);
        if (command->cmd == LC_UUID) {
            for (uint8_t byte : reinterpret_cast<const uuid_command*>(p)->uuid) {
                char hex[3];
                std::snprintf(hex, sizeof(hex), "%02x", byte);
                id += hex;
            }
            break;
        }
        p += command->cmdsize;
    }
    return id;
}
#else
// whether a loaded object is the one this code is in: band3's executable, or
// on Android its library, in a process whose executable is Android's own
bool IsBand3(const dl_phdr_info* info) {
    const auto here = reinterpret_cast<uintptr_t>(&IsBand3);
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)& ph = info->dlpi_phdr[i];
        const uintptr_t start = info->dlpi_addr + ph.p_vaddr;
        if (ph.p_type == PT_LOAD && here >= start && here - start < ph.p_memsz) return true;
    }
    return false;
}

// band3's GNU build id, in hex, from dl_iterate_phdr's objects
int ReadBuildId(dl_phdr_info* info, size_t, void* out) {
    if (!IsBand3(info)) return 0;
    auto* id = static_cast<std::string*>(out);
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_NOTE) continue;
        const auto* p = reinterpret_cast<const uint8_t*>(info->dlpi_addr + ph.p_vaddr);
        const uint8_t* end = p + ph.p_memsz;
        while (p + sizeof(ElfW(Nhdr)) <= end) {
            const auto* note = reinterpret_cast<const ElfW(Nhdr)*>(p);
            const uint8_t* name = p + sizeof(*note);
            const uint8_t* desc = name + ((note->n_namesz + 3) & ~3u);
            if (note->n_type == NT_GNU_BUILD_ID && note->n_namesz == 4 &&
                std::memcmp(name, "GNU", 4) == 0) {
                for (uint32_t j = 0; j < note->n_descsz; j++) {
                    char hex[3];
                    std::snprintf(hex, sizeof(hex), "%02x", desc[j]);
                    *id += hex;
                }
                return 1;
            }
            p = desc + ((note->n_descsz + 3) & ~3u);
        }
    }
    return 1;
}
#endif

void SetUpReportFile() {
#ifndef __ANDROID__
    const auto exe = band3::ProcessExecutable();
    if (exe.empty()) return;
    g_report.folder = exe.parent_path() / "logs";
#endif  // Android's folder can't be told this early: UseAppFolder
    g_report.started = UtcNow();
    g_report.path = g_report.folder / band3::crash_report::ReportFileName(
                                          g_report.started, uint32_t(getpid()));
#ifdef __APPLE__
    g_report.exe = band3::crash_report::ElfExeId(ReadExecutableUuid());
#else
    std::string id;
    dl_iterate_phdr(ReadBuildId, &id);
    g_report.exe = band3::crash_report::ElfExeId(id);
#endif
}

// appends to this run's report, the header first; try_lock, so a crash while
// another report is being written doesn't deadlock
bool WriteReport(const std::string& text) {
    std::unique_lock lock(g_report_mutex, std::try_to_lock);
    if (!lock || g_report.path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(g_report.folder, ec);
    FILE* f = Open(g_report.path, "ab");
    if (!f) return false;
    if (!g_report.header_written) {
        band3::crash_report::Run run;
        run.build = band3::BuildTag();
        run.exe = g_report.exe;
        run.started = g_report.started;
        run.pid = uint32_t(getpid());
        run.renderer = REXCVAR_GET(renderer);
        std::fputs(band3::crash_report::FormatHeader(run).c_str(), f);
        g_report.header_written = true;
    }
    std::fputs(text.c_str(), f);
    std::fclose(f);
    return true;
}

// what ended this run, for the next start's notice: the first one, since
// std::terminate goes on to abort()
void RecordFatal(band3::crash_report::Kind kind) {
    std::unique_lock lock(g_report_mutex, std::try_to_lock);
    if (!lock || g_report.path.empty() || g_report.fatal_recorded) return;
    g_report.fatal_recorded = true;
    band3::crash_report::LastCrash c;
    c.report = g_report.path.string();
    c.kind = kind;
    c.renderer = REXCVAR_GET(renderer);
    c.build = band3::BuildTag();
    if (FILE* f = Open(g_report.folder / "last_crash.txt", "wb")) {
        std::fputs(band3::crash_report::FormatLastCrash(c).c_str(), f);
        std::fclose(f);
    }
}

// recompiled functions by their host address, to their guest address
// (WatchGuestFaults fills it)
std::unordered_map<uintptr_t, uint32_t> g_guest_functions;

// where the function a frame is in starts, or 0
uintptr_t FunctionStart(uintptr_t pc, bool return_address) {
    // libgcc's looks at the byte before what it's given, for a return address,
    // which can be just past its function's end; LLVM's (macOS) at the byte itself
#ifdef __APPLE__
    const uintptr_t at = return_address ? pc - 1 : pc;
#else
    const uintptr_t at = return_address ? pc : pc + 1;
#endif
    return reinterpret_cast<uintptr_t>(_Unwind_FindEnclosingFunction(reinterpret_cast<void*>(at)));
}

// whether a function is one that writes crashes up (below), which every abort()
// has on its stack: it says nothing of which crash it was
bool WritesCrashes(uintptr_t start);

// "guest 0x82517400 (band3+0x1234)" for a recompiled function's frame, else
// module+offset, with where in the function for band3's own and the SDK's
std::string DescribeFrame(uintptr_t pc, bool return_address) {
    Dl_info dl{};
    std::string_view module = "?";
    uintptr_t base = 0;
    if (dladdr(reinterpret_cast<void*>(pc), &dl) && dl.dli_fname) {
        const char* slash = std::strrchr(dl.dli_fname, '/');
        module = slash ? slash + 1 : dl.dli_fname;
        base = reinterpret_cast<uintptr_t>(dl.dli_fbase);
    }
    Dl_info exe{};
    const bool own = base && ((dladdr(reinterpret_cast<void*>(&FunctionStart), &exe) && exe.dli_fbase == dl.dli_fbase) ||
                              module.starts_with("librex"));
    const uintptr_t start = own ? FunctionStart(pc, return_address) : 0;
    if (!start || start > pc || WritesCrashes(start)) {
        return band3::crash_report::FormatFrame(module, pc - base, std::nullopt, 0);
    }
    if (auto it = g_guest_functions.find(start); it != g_guest_functions.end()) {
        char guest[32];
        std::snprintf(guest, sizeof(guest), "guest 0x%08X (", it->second);
        return guest + band3::crash_report::FormatFrame(module, pc - base, std::nullopt, 0) + ")";
    }
    return band3::crash_report::FormatFrame(module, pc - base, pc - start, 0);
}

// this thread's stack, one frame a line (DescribeFrame), from `skip` frames
// in, or from the frame at `from` (a signal's faulting instruction: backtrace
// goes through the signal handler's frame to the code that faulted)
std::string Frames(int skip, uintptr_t from = 0) {
    void* frames[64];
    const int n = backtrace(frames, 64);
    int fault = -1;
    for (int i = skip; from && i < n; i++) {
        if (reinterpret_cast<uintptr_t>(frames[i]) == from) {
            skip = fault = i;
            break;
        }
    }
    std::string text;
    for (int i = skip; i < n; i++) {
        char number[16];
        std::snprintf(number, sizeof(number), "  #%02d ", i - skip);
        text += number + DescribeFrame(reinterpret_cast<uintptr_t>(frames[i]), i != fault) + "\n";
    }
    return text;
}

// writes the stack to the log and this run's report: from the frame at `from`
// if it's in it, else from DumpStack's caller
void DumpStack(const std::string& why, uintptr_t from = 0) {
    std::string text = "[crash-trace] " + why + " on thread " + std::to_string(ThreadId()) +
                       " at " + band3::crash_report::FormatUtc(UtcNow()) + " UTC\n" +
                       Frames(2, from);
    REXLOG_CRITICAL("{}", text);
    if (WriteReport(text)) REXLOG_CRITICAL("Crash report: {}", g_report.path.string());
    rex::GetLogger().Flush();
}

// whether a fault at `address` is this thread running off the end of its
// stack: in the guard pages below it, or its last pages
bool StackOverflow(uintptr_t address) {
#ifdef __APPLE__
    // macOS gives the stack's top (its highest address) and size
    const size_t size = pthread_get_stacksize_np(pthread_self());
    void* const low = static_cast<char*>(pthread_get_stackaddr_np(pthread_self())) - size;
#else
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return false;
    void* low = nullptr;
    size_t size = 0;
    pthread_attr_getstack(&attr, &low, &size);
    pthread_attr_destroy(&attr);
#endif
    constexpr uintptr_t kSlack = 64 * 1024;
    const uintptr_t bottom = reinterpret_cast<uintptr_t>(low);
    return address + kSlack >= bottom && address < bottom + kSlack;
}

std::string DescribeSignal(int sig, const siginfo_t* info) {
    std::string text;
    switch (sig) {
        case SIGSEGV:
            text = info && StackOverflow(reinterpret_cast<uintptr_t>(info->si_addr))
                       ? "stack overflow (SIGSEGV)"
                       : "segmentation fault (SIGSEGV)";
            break;
        case SIGBUS: text = "bus error (SIGBUS)"; break;
        case SIGILL: text = "illegal instruction (SIGILL)"; break;
        case SIGFPE: text = "arithmetic error (SIGFPE)"; break;
        case SIGABRT: return "abort()";
        default: text = "signal " + std::to_string(sig); break;
    }
    if ((sig == SIGSEGV || sig == SIGBUS) && info) {
        const char* why = sig == SIGSEGV && info->si_code == SEGV_MAPERR   ? "nothing mapped at "
                          : sig == SIGSEGV && info->si_code == SEGV_ACCERR ? "no access to "
                                                                           : "at ";
        char where[64];
        std::snprintf(where, sizeof(where), ", %s0x%016llX", why,
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
        text += where;
    }
    return text;
}

constexpr int kFatalSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
std::atomic<unsigned> g_crashing_thread{0};
std::atomic<bool> g_crash_written{false};

// The run's first crash: its report, from the frame at `pc` if it's given, and
// last_crash.txt. A crash on another thread meanwhile waits for it, so band3
// doesn't end halfway through.
void ReportCrash(const std::string& why, uintptr_t pc, band3::crash_report::Kind kind) {
    unsigned expected = 0;
    if (g_crashing_thread.compare_exchange_strong(expected, ThreadId())) {
        DumpStack(why, pc);
        RecordFatal(kind);
        g_crash_written = true;
    } else if (expected != ThreadId()) {
        for (int i = 0; i < 1000 && !g_crash_written; i++) usleep(10000);
    }
}

void OnFatalSignal(int sig, siginfo_t* info, void* context) {
    // a fault's frames from where it happened; abort()'s from the handler's caller
    const auto* uc = static_cast<const ucontext_t*>(context);
#if defined(__APPLE__) && defined(__aarch64__)
    // through macOS's accessor: the field is opaque where pointers are signed
    const uintptr_t pc = sig != SIGABRT && uc && uc->uc_mcontext
                             ? uintptr_t(__darwin_arm_thread_state64_get_pc(uc->uc_mcontext->__ss))
                             : 0;
#elif defined(__APPLE__)
    const uintptr_t pc = sig != SIGABRT && uc && uc->uc_mcontext ? uintptr_t(uc->uc_mcontext->__ss.__rip) : 0;
#elif defined(__aarch64__)
    const uintptr_t pc = sig != SIGABRT && uc ? uintptr_t(uc->uc_mcontext.pc) : 0;
#else
    const uintptr_t pc = sig != SIGABRT && uc ? uintptr_t(uc->uc_mcontext.gregs[REG_RIP]) : 0;
#endif
    ReportCrash(DescribeSignal(sig, info), pc,
                sig == SIGABRT ? band3::crash_report::Kind::kAbort
                               : band3::crash_report::Kind::kException);
    // the default action, a core dump where the system keeps them: abort()
    // raises again, and a fault happens again once this returns
    signal(sig, SIG_DFL);
}

void OnTerminate() {
    std::string what = "std::terminate";
    if (auto e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            what += std::string(" (uncaught ") + typeid(ex).name() + ": " + ex.what() + ")";
        } catch (...) {
            what += " (uncaught non-std exception)";
        }
    }
    DumpStack(what);
    RecordFatal(band3::crash_report::Kind::kTerminate);
    std::abort();
}

// An exception the SDK hands its handlers, last of them. Once set up the SDK
// takes SIGSEGV and SIGILL, and doesn't hand one its handlers pass by on to
// OnFatalSignal, so this is where a crash shows. A guest access violation is
// logged with the frames it happened in, the game's by guest address (as in
// band3_functions.toml) and the rest for tools/symbolize.py to name: the game
// may handle it. Any other is band3's crash.
bool OnSdkException(rex::platform::Exception* ex, void*) {
    using rex::platform::Exception;
    const bool access = ex->GetCode() == Exception::Code::kAccessViolation;
    const uint64_t fault = access ? ex->GetFaultAddress() : 0;
    const auto operation = access ? ex->GetAccessViolationOperation()
                                  : Exception::AccessViolationOperation::kUnknown;
    const char* op = operation == Exception::AccessViolationOperation::kWrite  ? "write of"
                     : operation == Exception::AccessViolationOperation::kRead ? "read of"
                                                                               : "access to";
    if (auto* memory = access ? band3::sdk::Membase() : nullptr) {
        const uint64_t membase = reinterpret_cast<uint64_t>(band3::sdk::Membase());
        // the guest's address space and the physical memory mapped after it
        if (fault >= membase && fault - membase < (uint64_t(2) << 32)) {
            // the first few: one the game catches itself comes on every boot
            static std::atomic<int> reports{0};
            if (reports++ >= 8) return false;
            REXLOG_ERROR("Guest fault: {} guest 0x{:08X} on thread {}; the frames it was in, "
                         "innermost first (tools/symbolize.py names them):\n{}",
                         op, static_cast<uint32_t>(fault - membase), ThreadId(),
                         Frames(1, ex->GetPC()));
            rex::GetLogger().Flush();
            return false;  // not handled: the game's own handler, if any, or the crash
        }
    }
    char why[96];
    if (access) {
        std::snprintf(why, sizeof(why), "%s (SIGSEGV), %s 0x%016llX",
                      StackOverflow(fault) ? "stack overflow" : "segmentation fault", op,
                      static_cast<unsigned long long>(fault));
    } else {
        std::snprintf(why, sizeof(why), "illegal instruction (SIGILL)");
    }
    ReportCrash(why, ex->GetPC(), band3::crash_report::Kind::kException);
    // the default action, a core dump where the system keeps them, when it
    // happens again: in place of the SDK's handler
    signal(access ? SIGSEGV : SIGILL, SIG_DFL);
    return false;
}

bool WritesCrashes(uintptr_t start) {
    return start == reinterpret_cast<uintptr_t>(&Frames) || start == reinterpret_cast<uintptr_t>(&DumpStack) ||
           start == reinterpret_cast<uintptr_t>(&ReportCrash) || start == reinterpret_cast<uintptr_t>(&OnFatalSignal) ||
           start == reinterpret_cast<uintptr_t>(&OnTerminate) || start == reinterpret_cast<uintptr_t>(&OnSdkException);
}

// BAND3_CRASH_TEST's: past the end of a stack
int Recurse(int depth) {
    volatile char frame[4096];
    frame[0] = char(depth);
    return depth > 0 ? Recurse(depth + 1) + frame[0] : 0;
}

// the main thread's alternate signal stack, for its stack overflow: room for
// the SDK's handler and the report, which formats and logs
alignas(16) char g_signal_stack[256 * 1024];

// The SDK's SIGSEGV, SIGBUS and SIGILL handlers on the alternate stack, where
// a thread has one, as band3's are: the SDK installs them without, so a stack
// overflow killed band3 with no handler run.
void SdkHandlersOnAlternateStack() {
    for (int sig : {SIGSEGV, SIGBUS, SIGILL}) {
        struct sigaction action{};
        if (sigaction(sig, nullptr, &action) != 0) continue;
        if (action.sa_handler == SIG_DFL || action.sa_handler == SIG_IGN) continue;
        if (action.sa_flags & SA_ONSTACK) continue;
        action.sa_flags |= SA_ONSTACK;
        sigaction(sig, &action, nullptr);
    }
}

void InstallHandler(int sig) {
    struct sigaction action{};
    action.sa_sigaction = OnFatalSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    sigaction(sig, &action, nullptr);
}

struct Install {
    Install() {
        SetUpReportFile();
        stack_t stack{};
        stack.ss_sp = g_signal_stack;
        stack.ss_size = sizeof(g_signal_stack);
        sigaltstack(&stack, nullptr);
        for (int sig : kFatalSignals) InstallHandler(sig);
        std::set_terminate(OnTerminate);
#ifdef __APPLE__
        // a peer that goes away is an error to send to, not the end of band3:
        // Linux's sends say so with MSG_NOSIGNAL, which macOS's headers may lack
        signal(SIGPIPE, SIG_IGN);
#endif
    }
} g_install;

}  // namespace

namespace band3::crash_trace {

#ifdef __ANDROID__
void UseAppFolder() {
    std::lock_guard lock(g_report_mutex);
    g_report.folder = AppFolder() / "logs";
    g_report.path = g_report.folder / g_report.path.filename();
}
#endif

void WatchGuestFaults() {
    for (const PPCFuncMapping* m = kPPCFuncMappings; m->host; m++) {
        g_guest_functions.emplace(reinterpret_cast<uintptr_t>(m->host), static_cast<uint32_t>(m->address));
    }
    rex::platform::ExceptionHandler::Install(OnSdkException, nullptr);
    SdkHandlersOnAlternateStack();
    // again, in place of the SDK's crash reporter's, which only logs: no report
    // or notice at the next start
    InstallHandler(SIGABRT);
    std::set_terminate(OnTerminate);
}

void RunCrashTest() {
    const char* test = std::getenv("BAND3_CRASH_TEST");
    if (!test || !*test) return;
    REXLOG_WARN("BAND3_CRASH_TEST={}: crashing on purpose", test);
    if (std::strcmp(test, "abort") == 0) std::abort();
    if (std::strcmp(test, "terminate") == 0) std::terminate();
    if (std::strcmp(test, "access-violation") == 0) {
        int* volatile nowhere = nullptr;
        *nowhere = 1;
    }
    if (std::strcmp(test, "stack-overflow") == 0) Recurse(1);
    REXLOG_WARN("BAND3_CRASH_TEST: unknown test (abort, terminate, access-violation or "
                "stack-overflow)");
}

std::string ShowLastCrashNotice() {
    const auto marker = g_report.folder / "last_crash.txt";
    FILE* f = Open(marker, "rb");
    if (!f) return {};
    std::string text;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) text.append(buf, n);
    std::fclose(f);
    // once: the notice is for the next start only
    std::error_code ec;
    std::filesystem::remove(marker, ec);
    const auto crash = band3::crash_report::ParseLastCrash(text);
    if (!crash) return {};
    REXLOG_WARN("The last run crashed; its report: {}", crash->report);
    const std::string notice = band3::crash_report::Notice(*crash);
    // SDL's message box needs no SDL_Init or window
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0,
         "OK"},
        {0, 1, "Open folder"},
        {0, 2, "Report"},
    };
    const SDL_MessageBoxData box{SDL_MESSAGEBOX_WARNING, nullptr, "band3", notice.c_str(),
                                 SDL_arraysize(buttons), buttons, nullptr};
    int chosen = 0;
    if (!SDL_ShowMessageBox(&box, &chosen)) return {};
    if (chosen == 1) {
        SDL_OpenURL(("file://" + g_report.folder.string()).c_str());
    }
    return chosen == 2 ? band3::crash_report::RunIdOf(crash->report) : std::string();
}

std::string RunId() {
    return band3::crash_report::RunIdOf(g_report.path.filename().string());
}

std::filesystem::path LogsFolder() { return g_report.folder; }

std::string GpuName() { return {}; }

}  // namespace band3::crash_trace

#endif
