// what earlier scans read of the content folders' files (package_scan.h), so a
// launch opens only new and changed ones
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "package_scan.h"

namespace band3::content {

// A file is the one read before while its path, size and modified time stay the
// same, as for band3_package_songs.json (package_songs.h). Files that aren't
// packages are remembered too: a Clone Hero library is thousands of them.
class HeaderCache {
public:
    struct Stamp {
        uint64_t size = 0;
        int64_t modified = 0;
        bool operator==(const Stamp&) const = default;
    };
    struct Entry {
        Stamp stamp;
        std::optional<PackageHeader> header;  // none: not a package
    };

    // what path's file held when it was last read; none when it isn't known or
    // has changed. Scans call this and Add from many threads
    std::optional<Entry> Find(const std::filesystem::path& path, const Stamp& stamp);
    void Add(const std::filesystem::path& path, const Stamp& stamp, std::optional<PackageHeader> header);
    // path's file is another one now
    void Forget(const std::filesystem::path& path);

    // replaces everything with what Save wrote; false (and empty) when file is
    // missing, damaged or another version's
    bool Load(const std::filesystem::path& file);
    // Writes the files found or added since Load, and with keep_unseen the rest
    // too (a folder couldn't be read, so they may still be there). Does nothing
    // when that's what the file has already. "" or why it couldn't
    std::string Save(const std::filesystem::path& file, bool keep_unseen);

    // the files added: those read rather than remembered
    size_t added() const;

private:
    struct Known {
        Entry entry;
        bool seen = false;
    };
    mutable std::mutex mutex_;
    std::map<std::filesystem::path, Known> known_;
    size_t added_ = 0;
    bool changed_ = false;
};

}
