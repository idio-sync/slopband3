#include "live_content.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <set>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <format>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/xam/content_manager.h>
#include "src/config.h"
#include "src/paths.h"
#include "src/settings.h"
#include <rex/filesystem/mount.h>
#include "clonehero_import.h"
#include "content_import.h"
#include "header_cache.h"
#include "open_ahead.h"
#include "package_list.h"
#include "stfs_provider.h"

namespace band3::content {

namespace {

// the scan's result; leaked, so a scan still waiting on a network share when
// the game quits never writes to a destroyed object
struct Scan {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    bool late = false;  // the listings' wait ran out first
    // only ever added to once done, so FindLivePackage's pointers stay good
    PackageList list;
};

Scan& TheScan() {
    static Scan* scan = new Scan;
    return *scan;
}

// XN_LIVE_CONTENT_INSTALLED, which PlatformMgr::Poll turns into a ContentInstalledMsg
constexpr uint32_t kXnLiveContentInstalled = 0x02000007;
// band3 is closing: the kernel may be going, so nothing more is announced
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_started{false};

// tells the game of packages it hasn't listed, as the console told it of
// content it had installed: PlatformMgr passes it on as a ContentInstalledMsg,
// which marks XboxContentMgr's content changed, so its next refresh lists it
// again. Not with the scan's lock held, which the game's listings take inside
// a kernel call.
void Announce() {
    if (g_stopping) return;
    if (auto* kernel = band3::sdk::Runtime()) kernel->GetNotificationBroadcaster().BroadcastNotification(kXnLiveContentInstalled, 0);
}

std::mutex g_mutex;
rex::filesystem::IFileSystem* g_fs = nullptr;
// band3's mounts: lower-cased root name -> device mount path
std::map<std::string, std::string> g_mounts;
int g_next_mount = 0;

std::string Lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    });
    return out;
}

std::string Upper(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    });
    return out;
}

void Finish(std::vector<Package> packages, std::vector<DroppedPackage> dropped) {
    auto& scan = TheScan();
    bool late;
    {
        std::lock_guard lock(scan.mutex);
        scan.list.Assign(std::move(packages), std::move(dropped));
        scan.done = true;
        late = scan.late && !scan.list.packages().empty();
    }
    scan.cv.notify_all();
    // a listing gave the game none while the scan ran: it lists them again now
    if (late) Announce();
}

// the setting's folders, and their names for the log
std::vector<std::filesystem::path> Folders(const std::string& setting, std::string& names) {
    auto folders = ContentFolders(setting);
    for (const auto& folder : folders) {
        if (!names.empty()) names += " | ";
        names += rex::string::PathToUTF8(folder);
    }
    return folders;
}

void RunScan(std::string setting, std::filesystem::path user_data) {
    const auto start = std::chrono::steady_clock::now();
    std::string names;
    auto folders = Folders(setting, names);
    // as the player set them, the missing default one too: a converted song's
    // package is kept while its folder can't be reached (PlanStartup), so a
    // missing "songs" mustn't read as every song gone
    const std::vector<std::filesystem::path> configured = folders;

    // no songs folder is how band3 ships, so that alone, for an unchanged default, stays quiet
    std::error_code ec;
    if (setting == "songs" && folders.size() == 1 && !std::filesystem::is_directory(folders[0], ec)) {
        REXLOG_DEBUG("content: no folder {}", names);
        folders.clear();
        names.clear();
    }

    // the player's own folders, where Clone Hero and YARG songs are looked for
    const std::vector<std::filesystem::path> content_folders = folders;

    // Imported disc songs (<user data>/imports/<game>/songs) come after
    // content_folders so any official export DLC the player already owns wins.
    for (const auto& imported : content_import::ImportedSongFolders(user_data)) {
        if (!names.empty()) names += " | ";
        names += rex::string::PathToUTF8(imported);
        folders.push_back(imported);
    }

    // Clone Hero and YARG songs' packages (clonehero_import.h): the old ones of
    // songs gone or changed go first, alongside the scan of the rest, and then
    // the folder is scanned, last, as it has no game manifest of its own
    std::thread prepare([&] { clonehero::PrepareAtStartup(user_data, configured); });

    std::vector<std::string> problems;
    std::vector<DroppedPackage> dropped;
    // what the last launch read of each file, so an unchanged one isn't opened
    HeaderCache cache;
    const std::filesystem::path cache_file = user_data / "band3_package_headers.bin";
    if (!user_data.empty()) cache.Load(cache_file);
    auto packages = ScanFolders(folders, kRb3TitleIds, &problems, &dropped, &cache);
    prepare.join();
    const std::filesystem::path converted = clonehero::SongsFolder(user_data);
    if (!user_data.empty() && std::filesystem::is_directory(converted, ec)) {
        if (!names.empty()) names += " | ";
        names += rex::string::PathToUTF8(converted);
        std::set<std::string> ids;
        for (const auto& package : packages) ids.insert(package.header.content_id);
        for (auto& package : ScanFolders({converted}, kRb3TitleIds, &problems, nullptr, &cache)) {
            if (!ids.insert(package.header.content_id).second) {
                const auto kept = std::ranges::find(packages, package.header.content_id,
                                                    [](const Package& p) { return p.header.content_id; });
                dropped.push_back({package.path, kept->path});
                continue;
            }
            packages.push_back(std::move(package));
        }
    }
    for (const auto& problem : problems) REXLOG_WARN("content: {}", problem);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    REXLOG_INFO("content: {} packages from {} in {} ms ({} files read)", packages.size(),
                names.empty() ? "no folders" : names, ms, cache.added());
    if (!dropped.empty()) REXLOG_INFO("content: {} copies of packages left out", dropped.size());
    Finish(std::move(packages), std::move(dropped));
    if (!user_data.empty()) {
        // with a folder out of reach, what's known of its files is kept for when it's back
        if (const std::string problem = cache.Save(cache_file, !problems.empty()); !problem.empty()) {
            REXLOG_WARN("content: {}", problem);
        }
    }
    // then the Clone Hero songs not converted yet, in the background
    clonehero::StartAfterScan(user_data, content_folders);
}

using Provider = std::shared_ptr<rex::filesystem::IFileSystemProvider>;

// leaked, as the scan is: one may still be opening when the game quits
OpenAhead<Provider>& PackagesAhead() {
    static auto* ahead = new OpenAhead<Provider>([](const std::filesystem::path& path) {
        Provider provider = OpenStfsProvider(path, nullptr);
        if (!provider) return provider;
        // The game reads the song list next. Reading it here has Windows keep
        // it, so the game's own read doesn't wait for the network.
        constexpr size_t kMost = size_t{4} << 20;
        if (auto songs = provider->Open("songs\\songs.dta")) {
            std::vector<rex::u8> bytes(std::min<size_t>((*songs)->GetSize(), kMost));
            (void)(*songs)->Read(bytes, 0);
        }
        return provider;
    });
    return *ahead;
}

// band3's mount of root_name, if any; g_mutex held
bool UnmountLocked(std::string_view root_name) {
    auto it = g_mounts.find(Lower(root_name));
    if (it == g_mounts.end()) return false;
    // files the game still has open on the package go first, as the SDK's own
    // close does: one left open points into the device about to be freed, and the
    // SDK's next close walks every open file (std::bad_alloc from a freed path)
    band3::sdk::Runtime()->GetContentManager().CloseOpenedFilesFromContent(root_name);
    (void)g_fs->Unlink(std::string(root_name) + ":");
    (void)g_fs->Unmount(it->second);
    g_mounts.erase(it);
    return true;
}

}  // namespace

std::vector<std::filesystem::path> ContentFolders(std::string_view setting) {
    const auto anchor = IniAnchor();
    std::vector<std::filesystem::path> folders;
    for (const auto& entry : paths::SplitList(setting)) {
        folders.push_back(paths::Resolve(entry, anchor));
    }
    return folders;
}

void StartLiveContent(rex::filesystem::IFileSystem* fs) {
    g_fs = fs;
    g_started = true;
    // an unreachable network share can take tens of seconds to give up on
    std::thread(RunScan, REXCVAR_GET(content_folders), UserDataRoot()).detach();
}

std::vector<Package> LivePackages() {
    // a big library on a slow network folder can take longer than this, and the
    // game waits on each listing
    static const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    auto& scan = TheScan();
    std::unique_lock lock(scan.mutex);
    if (scan.cv.wait_until(lock, deadline, [&] { return scan.done; })) {
        return {scan.list.packages().begin(), scan.list.packages().end()};
    }
    if (!scan.late) {
        scan.late = true;
        REXLOG_WARN("content: scanning the content folders took longer than 60 s, so their "
                    "packages aren't listed until it's done");
    }
    return {};
}

bool LiveContentStarted() { return g_started; }

bool LiveContentScanned() {
    auto& scan = TheScan();
    std::lock_guard lock(scan.mutex);
    return scan.done;
}

std::vector<DroppedPackage> DroppedPackages() {
    auto& scan = TheScan();
    std::lock_guard lock(scan.mutex);
    return scan.list.dropped();
}

const Package* FindLivePackage(std::string_view file_name) {
    auto& scan = TheScan();
    std::lock_guard lock(scan.mutex);
    if (!scan.done) return nullptr;
    return scan.list.Find(Upper(file_name));
}

size_t AddLivePackages(const std::vector<std::filesystem::path>& files) {
    auto& scan = TheScan();
    {
        // the first scan may not have read these yet, or may have missed them
        std::unique_lock lock(scan.mutex);
        scan.cv.wait(lock, [&] { return scan.done || g_stopping; });
        if (g_stopping) return 0;
    }
    std::vector<Package> found;
    for (const auto& file : files) {
        {
            std::lock_guard lock(scan.mutex);
            if (scan.list.Knows(file)) continue;
        }
        if (auto package = ReadPackage(file, kRb3TitleIds)) found.push_back(std::move(*package));
    }
    size_t added = 0;
    {
        std::lock_guard lock(scan.mutex);
        // Another file of a package already listed (a copy, or a newer version)
        // is left out: the game reads the one it has until the next launch
        for (const Package* package : scan.list.Add(std::move(found))) {
            REXLOG_INFO("content: found {} ({})", rex::string::PathToUTF8(package->path),
                        package->header.content_id);
            added++;
        }
    }
    if (added) Announce();
    return added;
}

void StopLiveContent() {
    g_stopping = true;
    clonehero::Stop();
    TheScan().cv.notify_all();
}

void OpenPackagesAhead(const std::vector<std::string>& file_names) {
    for (const std::string& name : file_names) {
        if (const Package* package = FindLivePackage(name)) PackagesAhead().Start(package->path);
    }
}

void ForgetPackagesAhead() { PackagesAhead().Clear(); }

bool MountLivePackage(const Package& package, std::string_view root_name) {
    // a package the SDK has open on this root goes first, as it does for CREATE_ALWAYS
    // (none once band3 is quitting, which the thread opening a package may outlive)
    rex::kernel::TitleRuntime* runtime = band3::sdk::Runtime();
    if (!runtime) return false;
    (void)runtime->GetContentManager().CloseContent(root_name);
    // opened ahead, if it was; waited for here, not with the lock held
    Provider provider = PackagesAhead().Take(package.path).value_or(nullptr);
    std::lock_guard lock(g_mutex);
    UnmountLocked(root_name);  // band3's own earlier mount of this root, if any
    const std::string mount = std::format("\\Device\\Band3Content\\{}", ++g_next_mount);
    rex::filesystem::MountEntry entry;
    entry.path = mount;
    // read by band3 (stfs_provider.h), which mounts a big pack without reading
    // all its hash tables; what it can't read (SVOD) by the SDK
    std::string why;
    if (!provider) provider = OpenStfsProvider(package.path, &why);
    if (provider) {
        entry.type = rex::filesystem::ProviderType::kProvider;
        entry.provider = std::move(provider);
        // the game's reads of it finish as an STFS package's do on the console
        entry.flags = rex::filesystem::MountFlags::kSTFS;
    } else {
        REXLOG_DEBUG("content: {}: {}, so the SDK reads it", rex::string::PathToUTF8(package.path), why);
        entry.type = rex::filesystem::ProviderType::kSTFS;
        entry.source = package.path;
    }
    if (auto mounted = g_fs->Mount(entry); !mounted) {
        REXLOG_WARN("content: can't read {}: {}", rex::string::PathToUTF8(package.path),
                    mounted.error().GetDescription());
        return false;
    }
    const std::string link = std::string(root_name) + ":";
    (void)g_fs->Unlink(link);
    if (auto linked = g_fs->Link(link, mount); !linked) {
        REXLOG_WARN("content: can't link {} to {}: {}", link, mount, linked.error().GetDescription());
        (void)g_fs->Unmount(mount);
        return false;
    }
    g_mounts[Lower(root_name)] = mount;
    return true;
}

bool UnmountLiveRoot(std::string_view root_name) {
    std::lock_guard lock(g_mutex);
    return UnmountLocked(root_name);
}

}  // namespace band3::content
