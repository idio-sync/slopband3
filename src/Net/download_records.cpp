#include "download_records.h"

#include <chrono>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>
#include "src/Content/package_scan.h"

namespace band3::rhythmverse {

namespace fs = std::filesystem;

namespace {

fs::path FromUtf8(std::string_view name) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
}

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// the whole file, or nullopt
std::optional<std::string> ReadWhole(const fs::path& path) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec) return std::nullopt;
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    std::ostringstream stream;
    if (size) stream << file.rdbuf();
    std::string text = stream.str();
    // a read that failed on the way ends like the file's end
    if (text.size() != size) return std::nullopt;
    return text;
}

// when the file was last written, in seconds since 1970; 0 when it can't say
int64_t WrittenAt(const fs::path& path) {
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    if (ec) return 0;
#ifdef _LIBCPP_VERSION
    // libc++ (macOS's) has no clock_cast; its file_clock converts itself
    const auto system_time = std::chrono::file_clock::to_sys(time);
#else
    const auto system_time = std::chrono::clock_cast<std::chrono::system_clock>(time);
#endif
    return std::chrono::duration_cast<std::chrono::seconds>(system_time.time_since_epoch()).count();
}

}

void RecordsStore::Load(const fs::path& folder) {
    const auto loaded = [&] {
        std::lock_guard lock(mutex_);
        return loaded_;
    };
    if (loaded()) return;
    // Windows doesn't replace a file that's being read, so no write meanwhile
    std::unique_lock write_lock(write_mutex_);
    if (loaded()) return;  // another thread read it while this one waited
    // no folder is one nothing was downloaded to yet, or a drive that isn't
    // there: a download makes it, or finds it again, and it's read then
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return;
    const fs::path path = folder / kRecordsFile;
    std::string text;
    if (const bool there = fs::exists(path, ec); there || ec) {
        auto read = ReadWhole(path);
        if (!read) {
            bool warn;
            {
                std::lock_guard lock(mutex_);
                warn = !std::exchange(warned_unreadable_, true);
            }
            if (warn) Warn("couldn't read " + Utf8(path) + ", so it's left as it is until it can be read");
            return;
        }
        text = std::move(*read);
    }
    DownloadRecords read = ParseRecords(text);
    // a record from before band3 kept when it downloaded: its file's time
    bool save = false;
    for (auto& [file_id, record] : read) {
        if (record.downloaded) continue;
        record.downloaded = WrittenAt(folder / FromUtf8(record.file_name));
        save = save || record.downloaded;
    }
    {
        std::lock_guard lock(mutex_);
        // a download that finished meanwhile is newer than the file
        for (auto& [file_id, record] : records_) {
            read.insert_or_assign(file_id, std::move(record));
            save = true;
        }
        records_ = std::move(read);
        check_ = ParseCheckState(text);
        loaded_ = true;
    }
    write_lock.unlock();
    if (save) Save(folder);
}

void RecordsStore::Save(const fs::path& folder) {
    std::lock_guard write_lock(write_mutex_);
    std::string text;
    {
        std::lock_guard lock(mutex_);
        if (!loaded_) return;
        text = FormatRecords(records_, check_);
    }
    const fs::path path = folder / kRecordsFile;
    fs::path temp = path;
    temp += content::kPartialSuffix;
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();  // a full disk may only show here
        if (!file) return Warn("couldn't write " + Utf8(temp));
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) Warn("couldn't write " + Utf8(path) + ": " + ec.message());
}

DownloadRecords RecordsStore::Current(const fs::path& folder) {
    if (folder.empty()) return {};
    Load(folder);
    DownloadRecords records;
    {
        std::lock_guard lock(mutex_);
        records = records_;
    }
    std::vector<std::string> in_place;
    for (const auto& [file_id, record] : records) {
        if (record.pending_hash.empty()) continue;
        std::error_code ec;
        const fs::path file = folder / FromUtf8(record.file_name);
        fs::path pending = file;
        pending += content::kPendingSuffix;
        if (!fs::exists(pending, ec) && fs::exists(file, ec)) in_place.push_back(file_id);
    }
    if (in_place.empty()) return records;
    {
        std::lock_guard lock(mutex_);
        for (const auto& file_id : in_place) {
            const auto it = records_.find(file_id);
            if (it == records_.end() || it->second.pending_hash.empty()) continue;
            it->second.hash = std::move(it->second.pending_hash);
            it->second.pending_hash.clear();
        }
        records = records_;
    }
    Save(folder);
    return records;
}

CheckState RecordsStore::Check() const {
    std::lock_guard lock(mutex_);
    return check_;
}

void RecordsStore::Change(const fs::path& folder,
                          const std::function<bool(DownloadRecords&, CheckState&)>& change) {
    // read first, so a record changed here isn't taken for one newer than the file's
    if (!folder.empty()) Load(folder);
    bool changed;
    {
        std::lock_guard lock(mutex_);
        changed = change(records_, check_);
    }
    if (changed && !folder.empty()) Save(folder);
}

}
