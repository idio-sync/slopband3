// The files inside an STFS package (CON/LIVE/PIRS), read on the host by their
// paths through band3's StfsReader (stfs_reader.h): the launcher's song list
// reads songs.dta out of packages, and the song audio reader a song's mogg.
// Nothing here goes through the game's file system.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace band3::content {

class StfsReader;

class PackageFiles {
public:
    ~PackageFiles();

    // the package at path, its file table read; nullptr (logged) when it isn't
    // an STFS package (SVOD packages aren't) or can't be read
    static std::unique_ptr<PackageFiles> Open(const std::filesystem::path& path);
    // the same for a package held in memory
    static std::unique_ptr<PackageFiles> Open(std::vector<uint8_t> package);

    // the size of the file at path inside the package (folders split by \ or /,
    // any case); none for a folder or a path the package doesn't have
    std::optional<uint64_t> Size(std::string_view path) const;

    // reads out.size() bytes of the file at path from offset; false when the
    // file is missing, the read runs past its end, or the package can't be read
    bool Read(std::string_view path, uint64_t offset, std::span<uint8_t> out);

private:
    explicit PackageFiles(std::unique_ptr<StfsReader> reader);

    std::unique_ptr<StfsReader> reader_;
    std::unordered_map<std::string, size_t> files_;  // lowercase \-path -> its node's place
};

}  // namespace band3::content
