#pragma once

// A stand-in for the ReXGlue SDK's (tests/stubs/rex/cvar.h).
#include <filesystem>
#include <string>

namespace rex {

inline std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

}
