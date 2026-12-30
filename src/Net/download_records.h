#pragma once
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include "rhythmverse.h"

// rhythmverse.json in the download folder: what band3 downloaded, and how far
// the update check read (rhythmverse.h's DownloadRecords and CheckState), for
// song_downloads.h. Any thread may ask; the folder may be on a slow drive, so
// not the game's.

namespace band3::rhythmverse {

inline constexpr std::string_view kRecordsFile = "rhythmverse.json";

class RecordsStore {
public:
    // warn is told what couldn't be read or written, for the log
    explicit RecordsStore(std::function<void(const std::string&)> warn = {}) : warn_(std::move(warn)) {}

    // The records, read from folder's file when first needed. While it can't
    // be read (a network drive that isn't up yet), they're this session's
    // alone and nothing is written, so what's in the file isn't lost; the next
    // call tries again, and the file's join this session's. An update that was
    // waiting is the version downloaded once it's in place (the content scan
    // puts it there, maybe after the first read).
    DownloadRecords Current(const std::filesystem::path& folder);
    CheckState Check() const;

    // changes them, and writes them when change says there's something to write
    void Change(const std::filesystem::path& folder,
                const std::function<bool(DownloadRecords&, CheckState&)>& change);

private:
    void Load(const std::filesystem::path& folder);
    void Save(const std::filesystem::path& folder);
    void Warn(const std::string& what) const {
        if (warn_) warn_(what);
    }

    std::function<void(const std::string&)> warn_;
    // held to read or write the file, and taken before mutex_: what's written
    // is what the records are by then, so the last write is never an older version
    std::mutex write_mutex_;
    mutable std::mutex mutex_;
    DownloadRecords records_;
    CheckState check_;
    bool loaded_ = false;
    bool warned_unreadable_ = false;
};

}
