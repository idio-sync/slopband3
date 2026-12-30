#pragma once
// Songs to drop, made up for the tests (drop_songs_test.cpp,
// song_zip_test.cpp): packages with a songs.dta of their own, Clone Hero song
// folders, and a folder that goes when the test ends.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "stfs_builder.h"

namespace drop_test {

namespace fs = std::filesystem;

inline fs::path U8(std::string_view text) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

struct TempFolder {
    fs::path path;
    TempFolder() {
        static std::atomic<int> count{0};
        const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        path = fs::temp_directory_path() / ("band3_drop_test_" + stamp + "_" + std::to_string(count++));
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    fs::path operator/(std::string_view name) const { return path / U8(name); }
};

inline void Write(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
}

inline std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

struct SongInfo {
    int id = 0;
    std::string title;
};

inline std::string Dta(const std::vector<SongInfo>& songs) {
    std::string out;
    for (const SongInfo& song : songs) {
        out += "(s" + std::to_string(song.id) + " (name \"" + song.title + "\") (artist \"Band\") (song (name \"songs/s/s\")) (song_id " +
               std::to_string(song.id) + "))\n";
    }
    return out;
}

// a package holding one small file at `folder`/`file`; its content ID is 20
// times the byte `id`
inline std::string AnyPackage(uint8_t id, std::string_view folder, std::string_view file, std::string_view text,
                           uint32_t type = 1, uint32_t title = 0x45410914) {
    using namespace stfs_test;
    std::vector<FileSpec> files;
    if (!folder.empty()) files.push_back({std::string(folder), 0xFFFF, true, false, {}, 0});
    files.push_back({std::string(file), uint16_t(folder.empty() ? 0xFFFF : 0), false, false, {2}, uint32_t(text.size())});
    Built built = Build(0, 4, files, title, type);
    const size_t at = kDataStart + size_t(DataBlock(2, 0)) * 0x1000;
    std::copy(text.begin(), text.end(), built.bytes.begin() + ptrdiff_t(at));
    std::fill_n(built.bytes.begin() + 0x32C, 20, id);
    return std::string(built.bytes.begin(), built.bytes.end());
}

inline std::string SongPackage(uint8_t id, const std::vector<SongInfo>& songs, uint32_t type = 1) {
    return AnyPackage(id, "songs", "songs.dta", Dta(songs), type);
}

inline std::string ContentId(uint8_t id) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (int i = 0; i < 20; i++) out += {kHex[id >> 4], kHex[id & 15]};
    return out;
}

// what's in a Clone Hero song's folder, by name
inline std::vector<std::pair<std::string, std::string>> CloneHeroFiles(std::string_view what) {
    return {{"song.ini", "[song]\nname=" + std::string(what)},
            {"notes.chart", "chart of " + std::string(what)},
            {"song.ogg", "audio of " + std::string(what)}};
}

inline void WriteCloneHero(const fs::path& folder, std::string_view what) {
    for (const auto& [name, text] : CloneHeroFiles(what)) Write(folder / name, text);
}

}
