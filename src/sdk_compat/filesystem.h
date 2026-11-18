// band3's access to host paths and the guest file system on rexglue v0.11, in
// place of v0.10's rex/filesystem.h.
//
// v0.10                                      v0.11
// rex::path_to_utf8                          rex::string::PathToUTF8
// rex::to_path                               rex::string::to_path
// rex::filesystem::GetExecutableFolder       rex::platform::GetExecutableFolder
// rex::filesystem::decode_fat_timestamp      rex::DecodeFATTimestamp
// VirtualFileSystem, Device, Entry, File     rex::filesystem::IFileSystem, mounts (file_system.h, mount.h)
// Runtime::instance()->user_data_root()      band3::sdk::UserRoot() (the path setting paths.user_root)

#pragma once

#include <filesystem>

#include <rex/chrono.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/file_system.h>
#include <rex/filesystem/mount.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/string/text.h>

namespace band3::sdk {

// where saves and per-player data go (v0.10's user data root)
inline std::filesystem::path UserRoot() {
  return REX_PATHS().user_root.Get();
}

}  // namespace band3::sdk
