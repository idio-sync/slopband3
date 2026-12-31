#include "game_search.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "src/Content/disc_image.h"
#include "src/Content/version_install.h"
#include "src/Content/xex_identity.h"

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

std::string Lower(std::string text) {
    for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// a folder's name as UTF-8, lowercased: path::string() converts to the
// system's code page on Windows and throws on names outside it
std::string LowerName(const fs::path& folder) {
    const std::u8string name = folder.filename().u8string();
    return Lower(std::string(name.begin(), name.end()));
}

// folders no game is copied into, and hidden ones
bool PassedOver(const fs::path& folder) {
    const std::string name = LowerName(folder);
    if (name.empty() || name[0] == '.' || name[0] == '$') return true;
    constexpr std::string_view kSystem[] = {
        "windows", "system volume information", "programdata", "appdata", "node_modules",
        "winsxs", "proc", "sys", "dev", "snap", "recovery", "msocache",
    };
    return std::ranges::find(kSystem, name) != std::end(kSystem);
}

bool ByName(const fs::path& a, const fs::path& b) { return LowerName(a) < LowerName(b); }

bool IsPacked(const fs::directory_entry& file, uint64_t bytes) {
    const std::string extension = LowerName(file.path().extension());
    if (extension != ".zip" && extension != ".7z" && extension != ".rar") return false;
    std::error_code ec;
    const uint64_t size = file.file_size(ec);
    return !ec && size >= bytes;
}

// a folder's folders, by name; `file` is given each of its files
template <class File>
std::vector<fs::path> ListFolder(const fs::path& folder, File&& file) {
    std::vector<fs::path> out;
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_directory(type_ec)) {
            if (!PassedOver(it->path())) out.push_back(it->path());
        } else if (it->is_regular_file(type_ec)) {
            file(*it);
        }
    }
    std::ranges::sort(out, ByName);
    return out;
}

bool HasExtension(const fs::directory_entry& file, std::string_view extension) {
    return LowerName(file.path().extension()) == extension;
}

// a Games on Demand copy of Rock Band 1 or 2: 1 or 2, or 0
int HoldsOlderOnDemand(const fs::path& folder) {
    const std::string name = LowerName(folder);
    if (name == "45410829" && !content::FindGodPackage(folder, 0x45410829).empty()) return 1;
    if (name == "45410869" && !content::FindGodPackage(folder, 0x45410869).empty()) return 2;
    return 0;
}

}

bool HoldsGame(const fs::path& folder) {
    std::error_code ec;
    return fs::is_regular_file(folder / "gen" / "main_xbox.hdr", ec);
}

bool HoldsGamesOnDemand(const fs::path& folder) {
    // by name first: the search asks this of every folder
    return LowerName(folder) == "45410914" && !content::FindGodPackage(folder, content::kRockBand3Title).empty();
}

bool HoldsVersion(const fs::path& folder) {
    std::error_code ec;
    return (fs::is_regular_file(folder / "default.xex", ec) &&
            fs::is_regular_file(folder / "gen" / "patch_xbox.hdr", ec)) ||
           content::HoldsTitleUpdate(folder);
}

std::vector<fs::path> ListFolders(const fs::path& folder) {
    return ListFolder(folder, [](const fs::directory_entry&) {});
}

std::vector<fs::path> ListFiles(const fs::path& folder, std::string_view extension) {
    std::vector<fs::path> files;
    ListFolder(folder, [&](const fs::directory_entry& file) {
        if (HasExtension(file, extension)) files.push_back(file.path());
    });
    std::ranges::sort(files, ByName);
    return files;
}

std::vector<fs::path> ListPacked(const fs::path& folder, uint64_t bytes) {
    std::vector<fs::path> files;
    ListFolder(folder, [&](const fs::directory_entry& file) {
        if (IsPacked(file, bytes)) files.push_back(file.path());
    });
    std::ranges::sort(files, ByName);
    return files;
}

bool NamedLikeRockBand3(const fs::path& file) {
    std::string name;
    for (const char c : LowerName(file.stem())) {
        if (std::isalnum(static_cast<unsigned char>(c))) name += c;
    }
    return name.find("rockband3") != std::string::npos || name.starts_with("rb3");
}

int NamedLikeOlderRockBand(const fs::path& file) {
    // without what's in brackets: the region, the languages
    std::string name;
    int brackets = 0;
    for (const char c : LowerName(file.stem())) {
        if (c == '(' || c == '[') brackets++;
        else if (c == ')' || c == ']') brackets = std::max(0, brackets - 1);
        else if (!brackets && std::isalnum(static_cast<unsigned char>(c))) name += c;
    }
    if (name == "rockband2" || name == "rb2") return 2;
    if (name == "rockband" || name == "rockband1" || name == "rb1") return 1;
    return 0;
}

FoundCopies FindGameCopies(std::span<const fs::path> roots, const SearchLimits& limits, const std::atomic<bool>* stop,
                           std::atomic<size_t>* looked_in) {
    const auto deadline = std::chrono::steady_clock::now() + limits.time;
    FoundCopies found;
    struct Pending {
        fs::path folder;
        int depth;
    };
    std::deque<Pending> queue;
    for (const fs::path& root : roots) queue.push_back({root, 0});
    size_t opened = 0;
    while (!queue.empty()) {
        if ((stop && stop->load()) || std::chrono::steady_clock::now() > deadline) break;
        const Pending next = std::move(queue.front());
        queue.pop_front();
        if (looked_in) ++*looked_in;
        // a copy's own folders hold no other
        if (HoldsGame(next.folder)) {
            found.folders.push_back(next.folder);
            continue;
        }
        if (HoldsGamesOnDemand(next.folder)) {
            found.on_demand.push_back(next.folder);
            continue;
        }
        if (const int game = HoldsOlderOnDemand(next.folder)) {
            found.older.push_back({game, next.folder});
            continue;
        }
        if (next.depth >= limits.depth) continue;
        if (++opened > limits.max_folders) break;
        std::vector<fs::path> images, packed;
        std::vector<OlderCopy> older;
        const auto file = [&](const fs::directory_entry& entry) {
            if (const int game = NamedLikeOlderRockBand(entry.path()); game && HasExtension(entry, ".iso")) {
                older.push_back({game, entry.path()});
            }
            if (!NamedLikeRockBand3(entry.path())) return;
            if (HasExtension(entry, ".iso")) images.push_back(entry.path());
            else if (IsPacked(entry, limits.packed_bytes)) packed.push_back(entry.path());
        };
        for (fs::path& child : ListFolder(next.folder, file)) queue.push_back({std::move(child), next.depth + 1});
        std::ranges::sort(images, ByName);
        std::ranges::sort(packed, ByName);
        std::ranges::sort(older, ByName, &OlderCopy::path);
        found.older.insert(found.older.end(), older.begin(), older.end());
        found.disc_images.insert(found.disc_images.end(), images.begin(), images.end());
        found.packed.insert(found.packed.end(), packed.begin(), packed.end());
    }
    return found;
}

std::vector<fs::path> SearchRoots() {
    std::vector<fs::path> roots;
    if (const char* only = std::getenv("BAND3_SEARCH_ROOT")) {
        roots.emplace_back(only);
        return roots;
    }
#ifdef _WIN32
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(drives & (1u << i))) continue;
        const std::string root = std::string(1, char('A' + i)) + ":\\";
        const UINT type = GetDriveTypeA(root.c_str());
        // the PC's own drives and USB ones, not network shares or optical drives
        if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE) roots.emplace_back(root);
    }
#elif defined(__ANDROID__)
    // the app's files on the shared storage, which rexglue's activity names
    // here: the one place both a computer can copy to and an app can read
    if (const char* files = std::getenv("XDG_DATA_HOME")) roots.emplace_back(files);
#else
    if (const char* home = std::getenv("HOME")) roots.emplace_back(home);
    for (const char* mounts : {"/media", "/run/media", "/mnt"}) {
        std::error_code ec;
        if (fs::is_directory(mounts, ec)) roots.emplace_back(mounts);
    }
#endif
    return roots;
}

std::string DriveText(std::string_view root, std::string_view label, uint64_t bytes) {
    std::string text(root);
    if (!label.empty()) text += "  " + std::string(label);
    if (bytes == 0) return text;
    char size[32];
    const double tb = double(bytes) / 1e12, gb = double(bytes) / 1e9, mb = double(bytes) / 1e6;
    if (tb >= 10) std::snprintf(size, sizeof(size), "%.0f TB", tb);
    else if (tb >= 1) std::snprintf(size, sizeof(size), "%.1f TB", tb);
    else if (gb >= 1) std::snprintf(size, sizeof(size), "%.0f GB", gb);
    else std::snprintf(size, sizeof(size), "%.0f MB", mb);
    return text + (label.empty() ? "  " : " \xC2\xB7 ") + size;
}

std::string DescribeRoot(const fs::path& root) {
    std::string label;
    uint64_t bytes = 0;
#ifdef _WIN32
    // an empty card reader answers at once, without asking for a disk
    DWORD old_mode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old_mode);
    wchar_t name[MAX_PATH + 1] = {};
    if (GetVolumeInformationW(root.c_str(), name, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0)) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
        if (n > 1) {
            label.resize(size_t(n - 1));
            WideCharToMultiByte(CP_UTF8, 0, name, -1, label.data(), n, nullptr, nullptr);
        }
        ULARGE_INTEGER total{};
        if (GetDiskFreeSpaceExW(root.c_str(), nullptr, &total, nullptr)) bytes = total.QuadPart;
    }
    SetThreadErrorMode(old_mode, nullptr);
#else
    std::error_code ec;
    const fs::space_info space = fs::space(root, ec);
    if (!ec) bytes = space.capacity;
#endif
    return DriveText(root.string(), label, bytes);
}

}
