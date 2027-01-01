#pragma once
#include <filesystem>
#include <rex/platform/file.h>

// The folder band3's own files are in: its game data ("assets"), logs and
// screenshots, and what a relative folder setting is relative to
// (config.cpp's IniAnchor). The executable's, so an install moves as one
// folder; on Android, where that's the read-only folder of the app's
// libraries, the SDK's app folder in the app's files on the shared storage
// (Android/data/<package>/files/band3), which a computer can copy to.

namespace band3 {

inline std::filesystem::path AppFolder() {
#ifdef __ANDROID__
    return rex::platform::GetUserConfigFolder("band3");
#else
    return rex::platform::GetExecutableFolder();
#endif
}

}
