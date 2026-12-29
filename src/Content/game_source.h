#pragma once
// The player's copy of the game, read on the host: a folder it was extracted
// to, or a disc image (.iso, Games on Demand) as it is, with a game version's
// files (Title Update 5's, Rock Band 3 Deluxe's) over either. The game mounts
// it as game:\ and the launcher reads its art from it, so both see the same
// files. Read-only: nothing here ever changes the player's copy.
//
// Paths are relative to game:\, `\` or `/` between folders, UTF-8 or Latin-1,
// in any case; "" is the root. Any thread may call these.
//
// No SDK here, so the unit tests check it; src/Content/disc_image.h opens a
// disc image with the SDK and gives its files to ExtentSource.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace band3::content {

// an open file; it may outlive the source it came from
class GameFile {
public:
    virtual ~GameFile() = default;
    virtual uint64_t Size() const = 0;
    // the bytes at `offset` into `out`: how many were read, fewer than asked
    // only at the file's end; nullopt if they can't be (a drive unplugged, an
    // image cut short)
    virtual std::optional<size_t> Read(uint64_t offset, std::span<uint8_t> out) = 0;
};

class GameSource {
public:
    struct Entry {
        std::string name;  // as the copy spells it, UTF-8; "" for the root
        bool directory = false;
        uint64_t size = 0;
        // false for a file whose bytes run past the end of its disc image
        bool complete = true;
    };

    virtual ~GameSource() = default;
    // nullopt when there's nothing at `path`
    virtual std::optional<Entry> Stat(std::string_view path) const = 0;
    // what's in a folder, each name once; empty when it isn't one
    virtual std::vector<Entry> List(std::string_view path) const = 0;
    // null when there's no file at `path`, or it can't be opened
    virtual std::unique_ptr<GameFile> Open(std::string_view path) const = 0;

    bool HasFile(std::string_view path) const;
    // a file's bytes, whole; nullopt when there's none, it's bigger than
    // `max`, or it can't all be read
    std::optional<std::vector<uint8_t>> ReadAll(std::string_view path, uint64_t max = uint64_t{1} << 30) const;
};

// a folder on this PC
std::shared_ptr<const GameSource> FolderSource(std::filesystem::path folder);

// `top`'s files over `base`'s: a file both have is top's, a folder both have
// lists both
std::shared_ptr<const GameSource> LayeredSource(std::shared_ptr<const GameSource> top,
                                                std::shared_ptr<const GameSource> base);

// a run of a file's bytes in one of a disc image's data files
struct Extent {
    uint32_t file = 0;  // which of the data files
    uint64_t offset = 0;
    uint64_t length = 0;
};
// a file or folder of a disc image, by its path from the image's root
struct ImageEntry {
    std::string path;
    bool directory = false;
    uint64_t size = 0;
    std::vector<Extent> extents;  // a file's bytes, in order
};
// A disc image's files, read out of its data files (the .iso itself, or a
// Games on Demand copy's Data0000...) with ordinary reads: a drive unplugged
// while playing is a failed read, not a crash.
std::shared_ptr<const GameSource> ExtentSource(std::vector<std::filesystem::path> data_files,
                                               std::vector<ImageEntry> entries);

}  // namespace band3::content
