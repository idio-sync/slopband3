#pragma once

// A stand-in for band3's layer over the SDK (cvar.h beside it).
#include <filesystem>
#include <string>

namespace rex::string {

inline std::string PathToUTF8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

}
