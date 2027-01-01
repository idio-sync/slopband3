#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "inflate.h"

// Reading a zip held in memory: a nightly's download, as an update unpacks it
// (src/Net/update_install.h). And one in a file, for a game version's
// (src/Content/version_install.h), too big to hold. Only what tools/package.py
// writes: entries stored or deflated, without zip64, encryption or more than
// one disk. A broken zip is an error, never a read past its end.

namespace band3::zip {

// zip's CRC-32 (the one zlib's crc32 computes), carried on from `crc` for data
// in pieces
uint32_t Crc32(std::string_view data, uint32_t crc = 0);

// a file in the zip, as its central directory lists it
struct Entry {
    std::string name;  // as stored: forward slashes, a trailing one for a directory
    uint16_t method = 0;  // 0 stored, 8 deflated
    uint32_t crc32 = 0;
    uint64_t compressed_size = 0;
    uint64_t size = 0;
    uint64_t offset = 0;  // of its local header, from the zip's start
    // its st_mode (permissions and type) when it was zipped on Unix
    std::optional<uint32_t> unix_mode;
    // ListAnyFile's: why this entry can't be extracted ("it's encrypted"); ""
    // for one that can
    std::string problem = {};
};

// every entry, in the central directory's order. nullopt, with `error` saying
// why, for anything that isn't a whole zip, or one with an entry this can't
// extract (zip64, encrypted, a method other than stored or deflated).
std::optional<std::vector<Entry>> List(std::string_view zip, std::string* error = nullptr);

// an entry's data, as List gave it for this zip. nullopt, with `error` saying
// why, when its data isn't within the zip, doesn't inflate, or doesn't match
// its size or CRC-32.
std::optional<std::string> Extract(std::string_view zip, const Entry& entry, std::string* error = nullptr);

// List for a zip in a file, of which only its end is read
std::optional<std::vector<Entry>> ListFile(const std::filesystem::path& zip, std::string* error = nullptr);

// List for a zip anybody may have made (a player's own, a song site's): zip64
// is read, and an entry this can't extract is listed with its `problem` rather
// than failing the rest. A zip of more than max_entries is refused before its
// list is read. What it says is still only what the zip claims.
std::optional<std::vector<Entry>> ListAnyFile(const std::filesystem::path& zip, size_t max_entries,
                                              std::string* error = nullptr);

// An entry's data, as ListFile gave it for this zip, handed to `write` in
// pieces. "" when all of it went and matched its size and CRC-32; otherwise
// why not, `write` having had some of it.
std::string ExtractFile(const std::filesystem::path& zip, const Entry& entry, const ByteWriter& write);

}
