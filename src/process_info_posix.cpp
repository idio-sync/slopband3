#ifndef _WIN32

#include "src/process_info.h"

#include <fstream>
#include <system_error>

#ifdef __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <cstdint>
#endif

namespace band3 {

std::vector<std::string> ProcessArgs() {
    std::vector<std::string> args;
#ifdef __APPLE__
    const int argc = *_NSGetArgc();
    char** argv = *_NSGetArgv();
    for (int i = 0; i < argc && argv && argv[i]; i++) args.emplace_back(argv[i]);
#else
    std::ifstream cmdline("/proc/self/cmdline", std::ios::binary);
    for (std::string arg; std::getline(cmdline, arg, '\0');) args.push_back(std::move(arg));
#endif
    return args;
}

std::filesystem::path ProcessExecutable() {
    std::error_code ec;
#ifdef __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);  // the size it needs
    std::string path(size, '\0');
    if (size == 0 || _NSGetExecutablePath(path.data(), &size) != 0) return {};
    path.resize(path.find('\0') == std::string::npos ? path.size() : path.find('\0'));
    std::filesystem::path resolved = std::filesystem::canonical(path, ec);
    return ec ? std::filesystem::path(path) : resolved;
#else
    std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : path;
#endif
}

}  // namespace band3

#endif
