#include "package_scan.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <system_error>
#include <thread>
#include "header_cache.h"

namespace band3::content {

namespace {

namespace fs = std::filesystem;

uint32_t U32(std::span<const uint8_t> b, size_t at) {
    return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3];
}

constexpr uint32_t kCon = 0x434F4E20, kLive = 0x4C495645, kPirs = 0x50495253;

std::string Utf8(const fs::path& path) {
    auto s = path.u8string();
    return std::string(s.begin(), s.end());
}

struct FolderScan {
    std::vector<Package> packages;
    std::vector<std::string> problems;
    std::vector<fs::path> pending;    // updates to put in place (ApplyRequests)
    std::vector<fs::path> set_aside;  // requests to set packages aside
};

// on a network share each read or listing is mostly waiting for the answer, so
// this many wait at once
constexpr size_t kReaders = 16;

// what path's first bytes say it is; not known when they couldn't be read
struct HeaderRead {
    bool known = false;
    std::optional<PackageHeader> header;  // none: not a package
};

HeaderRead ReadHeader(const fs::path& path) {
    std::vector<uint8_t> bytes(kHeaderBytes);
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) return {};
    return {true, ParsePackageHeader(bytes)};
}

std::optional<Package> PackageOf(const fs::path& path, const std::optional<PackageHeader>& header,
                                 std::span<const uint32_t> title_ids) {
    if (!header || std::ranges::find(title_ids, header->title_id) == title_ids.end()) return std::nullopt;
    return Package{path, *header};
}

// file's package, read only if cache (when there is one) doesn't know it
std::optional<Package> ReadListed(const fs::directory_entry& file, std::span<const uint32_t> title_ids,
                                  HeaderCache* cache) {
    if (IsSetAside(file.path())) return std::nullopt;
    // the size and time are the listing's: asking for them opens nothing
    std::error_code size_ec, time_ec;
    const HeaderCache::Stamp stamp{file.file_size(size_ec),
                                   int64_t(file.last_write_time(time_ec).time_since_epoch().count())};
    if (!size_ec && stamp.size < kHeaderBytes) return std::nullopt;
    if (size_ec || time_ec) cache = nullptr;
    if (cache) {
        if (const auto known = cache->Find(file.path(), stamp)) return PackageOf(file.path(), known->header, title_ids);
    }
    const HeaderRead read = ReadHeader(file.path());
    if (cache && read.known) cache->Add(file.path(), stamp, read.header);
    return PackageOf(file.path(), read.header, title_ids);
}

// the packages among files
std::vector<Package> ReadPackages(const std::vector<fs::directory_entry>& files,
                                  std::span<const uint32_t> title_ids, HeaderCache* cache) {
    std::vector<std::optional<Package>> read(files.size());
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t i; (i = next++) < files.size();) read[i] = ReadListed(files[i], title_ids, cache);
    };
    std::vector<std::thread> threads;
    for (size_t t = 1; t < std::min(kReaders, files.size()); t++) threads.emplace_back(work);
    work();
    for (auto& thread : threads) thread.join();
    std::vector<Package> packages;
    for (auto& package : read) {
        if (package) packages.push_back(std::move(*package));
    }
    return packages;
}

// a folder being listed
struct Listing {
    fs::path folder;
    std::vector<fs::directory_entry> files;
    std::vector<fs::path> subfolders;
    std::string problem;
};

void List(Listing& out) {
    std::error_code ec;
    fs::directory_iterator it(out.folder, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        out.problem = Utf8(out.folder) + ": " + ec.message();
        return;
    }
    while (it != fs::directory_iterator()) {
        const fs::directory_entry entry = *it;
        std::error_code entry_ec;
        // a symlink or junction isn't followed into, as recursive_directory_iterator doesn't
        if (entry.symlink_status(entry_ec).type() == fs::file_type::directory) {
            out.subfolders.push_back(entry.path());
        } else if (entry.is_regular_file(entry_ec)) {
            out.files.push_back(entry);
        }
        it.increment(ec);
        if (ec) {
            // the rest of this folder can't be listed; an iterator that failed
            // may not have moved, so it's dropped rather than tried again
            out.problem = Utf8(out.folder) + ": " + ec.message();
            return;
        }
    }
}

// one folder and its subfolders
FolderScan ScanFolder(const fs::path& folder, std::span<const uint32_t> title_ids, HeaderCache* cache) {
    FolderScan out;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        out.problems.push_back("no folder " + Utf8(folder));
        return out;
    }
    std::vector<fs::directory_entry> files;  // those whose headers are read after the walk
    for (const fs::directory_entry& entry : ListFiles(folder, out.problems)) {
        if (entry.path().extension() == fs::path(kPendingSuffix)) {
            out.pending.push_back(entry.path());
        } else if (entry.path().extension() == fs::path(kSetAsideRequestSuffix)) {
            out.set_aside.push_back(entry.path());
        } else {
            files.push_back(entry);
        }
    }
    out.packages = ReadPackages(files, title_ids, cache);
    return out;
}

// Puts the scans' pending updates in place, then sets aside the packages asked
// to be, and has the scans' packages follow. Only once every folder is read:
// Windows won't rename a file that's open, and folders that overlap ("songs"
// and "songs/rhythmverse") read the same one. They also list the same requests,
// so one already gone was done for another folder.
void ApplyRequests(std::vector<FolderScan>& scans, std::span<const uint32_t> title_ids, HeaderCache* cache) {
    std::error_code ec;
    for (FolderScan& scan : scans) {
        for (const fs::path& update : scan.pending) {
            if (fs::exists(update, ec)) {
                if (std::string problem = ApplyPendingUpdate(update); !problem.empty()) {
                    scan.problems.push_back(problem);
                    continue;
                }
            }
            // the old file may have been read already
            const fs::path target = fs::path(update).replace_extension();
            std::erase_if(scan.packages, [&](const Package& p) { return p.path == target; });
            if (cache) cache->Forget(target);
            if (auto package = ReadPackage(target, title_ids)) scan.packages.push_back(std::move(*package));
        }
    }
    for (FolderScan& scan : scans) {
        for (const fs::path& request : scan.set_aside) {
            if (fs::exists(request, ec)) {
                if (std::string problem = ApplySetAside(request); !problem.empty()) scan.problems.push_back(problem);
            }
            const fs::path target = fs::path(request).replace_extension();
            if (!fs::exists(target, ec)) {
                std::erase_if(scan.packages, [&](const Package& p) { return p.path == target; });
            }
        }
    }
}

}

// listed folder by folder: recursive_directory_iterator ends at its first
// error, which would lose the rest of the folder, and waits for one at a time
std::vector<fs::directory_entry> ListFiles(const fs::path& folder, std::vector<std::string>& problems) {
    std::deque<Listing> listings;  // a deque: those being listed stay put as more are added
    listings.push_back({folder});
    List(listings.front());
    std::mutex mutex;
    std::condition_variable cv;
    size_t next = 1;     // the first listing no thread has taken
    size_t running = 0;  // those taken and not done, which may add more
    auto add_subfolders = [&](const Listing& of) {  // mutex held, but for the first
        for (const fs::path& subfolder : of.subfolders) listings.push_back({subfolder});
    };
    add_subfolders(listings.front());
    auto work = [&] {
        std::unique_lock lock(mutex);
        while (true) {
            cv.wait(lock, [&] { return next < listings.size() || !running; });
            if (next == listings.size()) return;
            Listing& listing = listings[next++];
            running++;
            lock.unlock();
            List(listing);
            lock.lock();
            running--;
            add_subfolders(listing);
            cv.notify_all();
        }
    };
    if (listings.size() > 1) {
        std::vector<std::thread> threads;
        for (size_t t = 1; t < kReaders; t++) threads.emplace_back(work);
        work();
        for (auto& thread : threads) thread.join();
    }
    std::vector<fs::directory_entry> files;
    for (Listing& listing : listings) {
        std::ranges::move(listing.files, std::back_inserter(files));
        if (!listing.problem.empty()) problems.push_back(std::move(listing.problem));
    }
    return files;
}

std::optional<PackageHeader> ParsePackageHeader(std::span<const uint8_t> b) {
    if (b.size() < kHeaderBytes) return std::nullopt;
    PackageHeader h;
    h.magic = U32(b, 0);
    if (h.magic != kCon && h.magic != kLive && h.magic != kPirs) return std::nullopt;
    for (size_t i = 0; i < 16; i++) {
        const size_t at = 0x22C + i * 0x10;
        if (U32(b, at + 12)) h.license_mask |= U32(b, at + 8);
    }
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < 20; i++) {
        h.content_id += kHex[b[0x32C + i] >> 4];
        h.content_id += kHex[b[0x32C + i] & 0xF];
    }
    h.content_type = U32(b, 0x344);
    h.title_id = U32(b, 0x360);
    for (size_t i = 0; i < 128; i++) {
        char16_t c = char16_t(b[0x411 + i * 2] << 8 | b[0x411 + i * 2 + 1]);
        if (!c) break;
        h.display_name += c;
    }
    return h;
}

bool IsSetAside(const fs::path& path) {
    const fs::path ext = path.extension();
    return ext == fs::path(kPartialSuffix) || ext == fs::path(kPendingSuffix) ||
           ext == fs::path(kReplacedSuffix) || ext == fs::path(kSetAsideSuffix) ||
           ext == fs::path(kSetAsideRequestSuffix);
}

std::string RequestSetAside(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return Utf8(file) + " isn't there";
    fs::path done = file, request = file;
    done += kSetAsideSuffix;
    request += kSetAsideRequestSuffix;
    if (fs::exists(done, ec)) return Utf8(done) + " is there already: put it back or move it first";
    std::ofstream marker(request, std::ios::binary | std::ios::trunc);
    if (!marker) return "couldn't write " + Utf8(request);
    return {};
}

std::string ApplySetAside(const fs::path& request) {
    const fs::path file = fs::path(request).replace_extension();
    fs::path done = file;
    done += kSetAsideSuffix;
    std::error_code ec;
    std::string problem;
    if (!fs::exists(file, ec)) {
        problem = Utf8(file) + ": gone before it could be set aside";
    } else if (fs::exists(done, ec)) {
        problem = Utf8(file) + ": not set aside, as " + Utf8(done) + " is there already";
    } else {
        fs::rename(file, done, ec);
        if (ec) return Utf8(file) + ": couldn't set it aside: " + ec.message();  // asked again next time
    }
    fs::remove(request, ec);
    return problem;
}

std::vector<SetAsideFile> FindSetAside(const std::vector<fs::path>& folders) {
    std::vector<SetAsideFile> found;
    for (const fs::path& folder : folders) {
        std::error_code ec;
        fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code file_ec;
            if (!it->is_regular_file(file_ec)) continue;
            const fs::path ext = it->path().extension();
            const bool request = ext == fs::path(kSetAsideRequestSuffix);
            if (request || ext == fs::path(kSetAsideSuffix)) {
                found.push_back({fs::path(it->path()).replace_extension(), request});
            }
        }
    }
    std::ranges::sort(found, {}, &SetAsideFile::file);
    // folders that overlap meet the same file twice
    const auto same = [](const SetAsideFile& a, const SetAsideFile& b) {
        return a.file == b.file && a.next_launch == b.next_launch;
    };
    found.erase(std::unique(found.begin(), found.end(), same), found.end());
    return found;
}

std::string PutBack(const SetAsideFile& set_aside) {
    std::error_code ec;
    fs::path from = set_aside.file;
    if (set_aside.next_launch) {
        from += kSetAsideRequestSuffix;
        fs::remove(from, ec);  // gone already is as good
        if (ec) return "couldn't take back " + Utf8(from) + ": " + ec.message();
        return {};
    }
    from += kSetAsideSuffix;
    if (fs::exists(set_aside.file, ec)) {
        return Utf8(set_aside.file) + " is there again: move it before putting this one back";
    }
    fs::rename(from, set_aside.file, ec);
    if (ec) return "couldn't put back " + Utf8(set_aside.file) + ": " + ec.message();
    return {};
}

std::string ApplyPendingUpdate(const fs::path& pending) {
    const fs::path target = fs::path(pending).replace_extension();
    std::error_code ec;
    if (fs::exists(target, ec)) {
        fs::path kept = target;
        kept += kReplacedSuffix;
        for (int n = 2; fs::exists(kept, ec); n++) {
            kept = target;
            kept += "." + std::to_string(n) + std::string(kReplacedSuffix);
        }
        fs::rename(target, kept, ec);
        if (ec) return Utf8(target) + ": couldn't set it aside for its update: " + ec.message();
        fs::rename(pending, target, ec);
        if (ec) {
            // the old one goes back, so the song is still there
            std::error_code back;
            fs::rename(kept, target, back);
            return Utf8(pending) + ": couldn't put the update in place: " + ec.message();
        }
        return {};
    }
    fs::rename(pending, target, ec);
    if (ec) return Utf8(pending) + ": couldn't put the update in place: " + ec.message();
    return {};
}

std::optional<Package> ReadPackage(const fs::path& path, std::span<const uint32_t> title_ids) {
    if (IsSetAside(path)) return std::nullopt;
    return PackageOf(path, ReadHeader(path).header, title_ids);
}

std::vector<Package> ScanFolders(const std::vector<fs::path>& folders,
                                 std::span<const uint32_t> title_ids, std::vector<std::string>* problems,
                                 std::vector<DroppedPackage>* dropped, HeaderCache* cache) {
    // one thread a folder, so a slow network folder doesn't hold up a local one
    std::vector<FolderScan> scans(folders.size());
    // shared to read, exclusive to rename: another scan may be running (the asset import's)
    static std::shared_mutex files_mutex;
    {
        std::shared_lock lock(files_mutex);
        std::vector<std::thread> threads;
        for (size_t i = 0; i < folders.size(); i++) {
            threads.emplace_back([&, i] { scans[i] = ScanFolder(folders[i], title_ids, cache); });
        }
        for (auto& thread : threads) thread.join();
    }
    if (std::ranges::any_of(scans, [](const FolderScan& s) { return !s.pending.empty() || !s.set_aside.empty(); })) {
        std::lock_guard lock(files_mutex);
        ApplyRequests(scans, title_ids, cache);
    }
    // in path order, so which copy of a content ID comes first doesn't depend on
    // the order the file system lists (NTFS's is by name, ext4's by hash)
    for (auto& scan : scans) std::ranges::sort(scan.packages, {}, &Package::path);
    // combined in the folders' order, so the first found of a content ID is still the first listed
    std::vector<Package> found;
    std::map<std::string, fs::path> kept;  // content ID -> the file listed
    for (auto& scan : scans) {
        for (auto& package : scan.packages) {
            const auto [first, added] = kept.emplace(package.header.content_id, package.path);
            if (added) {
                found.push_back(std::move(package));
                continue;
            }
            std::error_code ec;
            const bool same = package.path == first->second || fs::equivalent(package.path, first->second, ec);
            if (dropped && !same) dropped->push_back({package.path, first->second});
        }
        if (problems) problems->insert(problems->end(), scan.problems.begin(), scan.problems.end());
    }
    return found;
}

}
