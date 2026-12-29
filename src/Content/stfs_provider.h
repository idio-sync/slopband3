// An Xbox 360 STFS package (CON/LIVE/PIRS) as a file tree the SDK can mount
// (rexglue's IFileSystemProvider), read by band3's StfsReader. The SDK's own
// STFS mount follows every file's block chain first, thousands of 4 KB reads
// for a 3-4 GB pack, each a round trip on a network share; this reads the file
// table, and a file's chain when the file is first read.
#pragma once
#include <filesystem>
#include <memory>
#include <string>

#include <rex/filesystem/file_system_provider.h>

namespace band3::content {

// the package at path; nullptr (and why, in error) when it isn't an STFS
// package (SVOD isn't) or can't be read. A file whose blocks are damaged fails
// its own reads, not the package.
std::shared_ptr<rex::filesystem::IFileSystemProvider> OpenStfsProvider(const std::filesystem::path& path,
                                                                       std::string* error);

}  // namespace band3::content
