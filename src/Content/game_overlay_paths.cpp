#include "game_overlay_paths.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

#include "src/text_encoding.h"

namespace band3::content {

namespace {

bool IsSeparator(char c) { return c == '\\' || c == '/'; }

// the rest of `path` after `prefix` (any case); nullopt if it doesn't start so
std::optional<std::string_view> After(std::string_view path, std::string_view prefix) {
    if (prefix.empty() || path.size() < prefix.size()) return std::nullopt;
    for (size_t i = 0; i < prefix.size(); i++) {
        const auto a = static_cast<unsigned char>(path[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) return std::nullopt;
    }
    return path.substr(prefix.size());
}

}  // namespace

std::optional<std::string> GameRelativePath(std::string_view guest_path,
                                            std::string_view game_device) {
    std::optional<std::string_view> rest;
    for (std::string_view drive : {std::string_view("game:"), std::string_view("d:")}) {
        if ((rest = After(guest_path, drive))) break;
    }
    if (!rest) {
        rest = After(guest_path, game_device);
        // the device itself, or a path in it: not another device that starts the same
        if (rest && !rest->empty() && !IsSeparator(rest->front())) rest.reset();
    }
    if (!rest) return std::nullopt;

    std::string relative;
    size_t start = 0;
    while (start <= rest->size()) {
        size_t end = start;
        while (end < rest->size() && !IsSeparator((*rest)[end])) end++;
        const std::string_view part = rest->substr(start, end - start);
        if (!part.empty() && part != ".") {
            if (!relative.empty()) relative += '\\';
            relative += part;
        }
        start = end + 1;
    }
    return text::AsUtf8(relative);
}

Route RouteOpen(const OpenIntent& intent, Presence writes, Presence data) {
    // what the writes folder has wins; a directory both have lists both
    if (writes == Presence::kDirectory) {
        return data == Presence::kDirectory ? Route::kMerged : Route::kWrites;
    }
    if (writes == Presence::kFile) return Route::kWrites;
    switch (data) {
        case Presence::kDirectory:
            return Route::kData;
        case Presence::kFile:
            if (!intent.write && intent.keep_contents) return Route::kData;
            return intent.keep_contents ? Route::kCopyUpThenWrites : Route::kParentsThenWrites;
        case Presence::kNone:
            return intent.create ? Route::kParentsThenWrites : Route::kData;
    }
    return Route::kData;
}

namespace {

// `relative` under `folder`, '\' and '/' both separators, read as UTF-8
std::filesystem::path Under(const std::filesystem::path& folder, std::string_view relative) {
    std::filesystem::path path = folder;
    size_t start = 0;
    while (start <= relative.size()) {
        size_t end = start;
        while (end < relative.size() && !IsSeparator(relative[end])) end++;
        const std::string_view part = relative.substr(start, end - start);
        if (!part.empty() && part != ".") {
            const std::string utf8 = text::AsUtf8(part);
            path /= std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
        }
        start = end + 1;
    }
    return path;
}

std::string Folded(std::string_view name) {
    std::string folded(name);
    for (char& c : folded) c = char(std::tolower(static_cast<unsigned char>(c)));
    return folded;
}

std::string Utf8Name(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

}  // namespace

std::filesystem::path HostPathIn(const std::filesystem::path& folder, std::string_view relative) {
    return Under(folder, relative);
}

Presence PresenceIn(const std::filesystem::path& folder, std::string_view relative) {
    if (folder.empty()) return Presence::kNone;
    std::error_code ec;
    const auto status = std::filesystem::status(Under(folder, relative), ec);
    if (ec) return Presence::kNone;
    if (std::filesystem::is_directory(status)) return Presence::kDirectory;
    if (std::filesystem::exists(status)) return Presence::kFile;
    return Presence::kNone;
}

bool GameFileExistsIn(const std::filesystem::path& writes, const std::filesystem::path& data,
                      std::string_view relative) {
    const Presence in_writes = PresenceIn(writes, relative);
    if (in_writes != Presence::kNone) return in_writes == Presence::kFile;
    return PresenceIn(data, relative) == Presence::kFile;
}

namespace {

// the names of the files (or folders) in both folders at `relative`, each once,
// the writes folder's spelling first
std::vector<std::string> EntriesIn(const std::filesystem::path& writes,
                                   const std::filesystem::path& data, std::string_view relative,
                                   bool dirs) {
    std::vector<std::string> names;
    std::vector<std::string> folded;
    for (const std::filesystem::path* folder : {&writes, &data}) {
        if (folder->empty()) continue;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(Under(*folder, relative), ec)) {
            if (dirs ? !entry.is_directory(ec) : !entry.is_regular_file(ec)) continue;
            std::string name = Utf8Name(entry.path());
            std::string key = Folded(name);
            if (std::find(folded.begin(), folded.end(), key) != folded.end()) continue;
            folded.push_back(std::move(key));
            names.push_back(std::move(name));
        }
    }
    return names;
}

}  // namespace

std::vector<std::string> GameFolderFilesIn(const std::filesystem::path& writes,
                                           const std::filesystem::path& data,
                                           std::string_view relative) {
    return EntriesIn(writes, data, relative, false);
}

std::vector<std::string> GameFolderDirsIn(const std::filesystem::path& writes,
                                          const std::filesystem::path& data,
                                          std::string_view relative) {
    return EntriesIn(writes, data, relative, true);
}

std::optional<std::vector<uint8_t>> ReadGameFileIn(const std::filesystem::path& writes,
                                                   const std::filesystem::path& data,
                                                   std::string_view relative) {
    // the folder GameFileExistsIn takes it from: the writes folder's whatever it has there
    const Presence in_writes = PresenceIn(writes, relative);
    const std::filesystem::path* folder = &writes;
    if (in_writes == Presence::kNone) {
        if (PresenceIn(data, relative) != Presence::kFile) return std::nullopt;
        folder = &data;
    } else if (in_writes != Presence::kFile) {
        return std::nullopt;
    }
    std::ifstream in(Under(*folder, relative), std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return bytes;
}

}  // namespace band3::content
