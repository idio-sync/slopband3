#include "steam_client.h"
#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#elif !defined(__APPLE__)
#include <cerrno>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace band3::steam {

namespace fs = std::filesystem;

namespace {

std::string Env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

#ifdef _WIN32

constexpr const wchar_t* kKey = L"Software\\Valve\\Steam";

fs::path RegistryPath(const wchar_t* name) {
    wchar_t value[1024] = {};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return {};
    // Steam writes them with forward slashes
    return fs::path(value).make_preferred();
}

bool Launch(const Client& client, const wchar_t* argument) {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    // its errors are the launcher's to say
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpFile = client.program.c_str();
    info.lpParameters = argument;
    info.lpDirectory = client.root.c_str();
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) != FALSE;
}

#elif !defined(__APPLE__)

// `program` left running on its own: the shell that starts it ends at once
bool Launch(const Client& client, const char* argument) {
    std::string script = "\"$0\"";
    if (*argument) script += " \"$1\"";
    script += " </dev/null >/dev/null 2>&1 &";
    std::string shell = "/bin/sh", option = "-c", program = client.program.string(), arg = argument;
    char* argv[] = {shell.data(), option.data(), script.data(), program.data(), arg.data(), nullptr};
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    // out of band3's session, so nothing that ends band3 ends it
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID);
    pid_t child = 0;
    const int error = posix_spawn(&child, shell.c_str(), nullptr, &attributes, argv, environ);
    posix_spawnattr_destroy(&attributes);
    if (error != 0) return false;
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// the program `name` is, by PATH; empty for none
fs::path InPath(const std::string& name) {
    const std::string path = Env("PATH");
    for (size_t at = 0; at <= path.size();) {
        const size_t end = std::min(path.find(':', at), path.size());
        const fs::path file = fs::path(path.substr(at, end - at)) / name;
        if (file.is_absolute() && access(file.c_str(), X_OK) == 0) return file;
        at = end + 1;
    }
    return {};
}

#endif

}

#ifdef _WIN32

std::optional<Client> FindClient() {
    Client client{.root = RegistryPath(L"SteamPath"), .program = RegistryPath(L"SteamExe")};
    if (client.root.empty()) return std::nullopt;
    std::error_code ec;
    if (client.program.empty()) client.program = client.root / "steam.exe";
    if (!fs::is_regular_file(client.program, ec)) return std::nullopt;
    return client;
}

uint32_t SignedInAccount() {
    DWORD id = 0, size = sizeof(id);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser",
                                        RRF_RT_REG_DWORD, nullptr, &id, &size);
    return status == ERROR_SUCCESS ? id : 0;
}

bool ClientRunning() {
    // another Windows user's Steam isn't this one's
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    bool found = false;
    for (BOOL more = Process32FirstW(snapshot, &process); more && !found; more = Process32NextW(snapshot, &process)) {
        DWORD its = 0;
        found = lstrcmpiW(process.szExeFile, L"steam.exe") == 0 && ProcessIdToSessionId(process.th32ProcessID, &its) &&
                its == session;
    }
    CloseHandle(snapshot);
    return found;
}

bool CloseClient(const Client& client) { return Launch(client, L"-shutdown"); }
bool StartClient(const Client& client) { return Launch(client, nullptr); }

#elif defined(__APPLE__)

std::optional<Client> FindClient() { return std::nullopt; }
uint32_t SignedInAccount() { return 0; }
bool ClientRunning() { return false; }
bool CloseClient(const Client&) { return false; }
bool StartClient(const Client&) { return false; }

#else

std::optional<Client> FindClient() {
    const std::string home = Env("HOME");
    if (home.empty()) return std::nullopt;
    for (const char* folder : {".steam/steam", ".local/share/Steam"}) {
        std::error_code ec;
        const fs::path root = fs::canonical(fs::path(home) / folder, ec);
        if (ec || !fs::is_directory(root / "userdata", ec)) continue;
        Client client{.root = root, .program = InPath("steam")};
        if (client.program.empty()) client.program = root / "steam.sh";
        if (fs::exists(client.program, ec)) return client;
    }
    return std::nullopt;
}

// Linux's Steam doesn't write it down as Windows' does: the last to sign in
// (PickLogin) is who's signed in
uint32_t SignedInAccount() { return 0; }

bool ClientRunning() {
    std::ifstream file(fs::path(Env("HOME")) / ".steam/steam.pid");
    long pid = 0;
    if (!(file >> pid) || pid <= 0) return false;
    // the file stays after it ends, and its number may be another program's
    std::ifstream name("/proc/" + std::to_string(pid) + "/comm");
    std::string comm;
    return std::getline(name, comm) && comm.starts_with("steam");
}

bool CloseClient(const Client& client) { return Launch(client, "-shutdown"); }
bool StartClient(const Client& client) { return Launch(client, ""); }

#endif

bool StartedFromSteam() {
    const std::string id = Env("SteamGameId");
    return !id.empty() && id != "0";
}

bool InGameMode() { return Env("XDG_CURRENT_DESKTOP") == "gamescope" || Env("XDG_SESSION_DESKTOP") == "gamescope"; }

}
