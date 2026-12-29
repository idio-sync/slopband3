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

namespace {

// `relative` with `\` between its parts, no `.` or empty ones, folded to lower case
std::string FoldedPath(std::string_view relative) {
    std::string out;
    size_t start = 0;
    while (start <= relative.size()) {
        size_t end = start;
        while (end < relative.size() && !IsSeparator(relative[end])) end++;
        const std::string_view part = relative.substr(start, end - start);
        if (!part.empty() && part != ".") {
            if (!out.empty()) out += '\\';
            out += Folded(text::AsUtf8(part));
        }
        start = end + 1;
    }
    return out;
}

// whether `relative` is one of the game data's hidden paths or inside one
bool IsHidden(const GameLayers& layers, std::string_view relative) {
    const std::string path = FoldedPath(relative);
    for (const std::string& hidden : layers.hidden) {
        const std::string h = FoldedPath(hidden);
        if (h.empty()) continue;
        if (path == h || (path.size() > h.size() && path.compare(0, h.size(), h) == 0 && path[h.size()] == '\\'))
            return true;
    }
    return false;
}

bool IsDataLayer(const GameLayers& layers, size_t index) { return index + 1 == layers.read_only.size(); }

// the game data's files, for the layer they are when it isn't a plain folder; null otherwise
const GameSource* SourceOf(const GameLayers& layers, size_t index) {
    return IsDataLayer(layers, index) ? layers.data.get() : nullptr;
}

}  // namespace

Presence PresenceInLayer(const GameLayers& layers, size_t index, std::string_view relative) {
    if (index >= layers.read_only.size()) return Presence::kNone;
    if (IsDataLayer(layers, index) && IsHidden(layers, relative)) return Presence::kNone;
    if (const GameSource* source = SourceOf(layers, index)) {
        const auto entry = source->Stat(relative);
        if (!entry) return Presence::kNone;
        return entry->directory ? Presence::kDirectory : Presence::kFile;
    }
    return PresenceIn(layers.read_only[index], relative);
}

namespace {

// the names of the files (or folders) in every folder at `relative`, each
// once, the first folder's spelling
std::vector<std::string> EntriesIn(const GameLayers& layers, std::string_view relative, bool dirs) {
    std::vector<std::string> names;
    std::vector<std::string> folded;
    for (const std::string& hidden : HiddenChildren(layers, relative)) folded.push_back(Folded(hidden));
    const size_t hidden_count = folded.size();
    auto add = [&](std::string name, bool skip_hidden) {
        std::string key = Folded(name);
        const auto begin = folded.begin() + (skip_hidden ? 0 : ptrdiff_t(hidden_count));
        if (std::find(begin, folded.end(), key) != folded.end()) return;
        folded.push_back(std::move(key));
        names.push_back(std::move(name));
    };
    auto list = [&](const std::filesystem::path& folder, bool skip_hidden) {
        if (folder.empty()) return;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(Under(folder, relative), ec)) {
            if (dirs ? !entry.is_directory(ec) : !entry.is_regular_file(ec)) continue;
            add(Utf8Name(entry.path()), skip_hidden);
        }
    };
    list(layers.writes, false);
    for (size_t i = 0; i < layers.read_only.size(); i++) {
        if (PresenceInLayer(layers, i, relative) != Presence::kDirectory) continue;
        if (const GameSource* source = SourceOf(layers, i)) {
            for (GameSource::Entry& entry : source->List(relative)) {
                if (entry.directory == dirs) add(std::move(entry.name), true);
            }
            continue;
        }
        list(layers.read_only[i], IsDataLayer(layers, i));
    }
    return names;
}

// the folder game:\'s file at `relative` is read from; null if it has none
// there. `source` is set instead when it's the game data's and that's no folder
const std::filesystem::path* FileFolder(const GameLayers& layers, std::string_view relative,
                                        const GameSource*& source) {
    source = nullptr;
    const Presence in_writes = PresenceIn(layers.writes, relative);
    if (in_writes != Presence::kNone) return in_writes == Presence::kFile ? &layers.writes : nullptr;
    const ReadOnlyFind found = FindReadOnly(layers, relative);
    if (found.presence != Presence::kFile) return nullptr;
    source = SourceOf(layers, found.layer);
    return &layers.read_only[found.layer];
}

GameLayers TwoFolders(const std::filesystem::path& writes, const std::filesystem::path& data) {
    GameLayers layers{writes, {}, {}};
    if (!data.empty()) layers.read_only.push_back(data);
    return layers;
}

}  // namespace

std::vector<std::string> HiddenIn(const std::filesystem::path& data,
                                  const std::vector<std::filesystem::path>& layers) {
    std::vector<std::string> hidden;
    if (data.empty()) return hidden;
    const auto base = data.lexically_normal();
    for (const auto& layer : layers) {
        const auto path = layer.lexically_normal();
        // layer's parts after data's, data's compared without regard to case
        auto it = path.begin();
        bool inside = true;
        for (const auto& part : base) {
            if (part.empty()) continue;
            while (it != path.end() && it->empty()) ++it;
            if (it == path.end() || Folded(Utf8Name(*it)) != Folded(Utf8Name(part))) {
                inside = false;
                break;
            }
            ++it;
        }
        if (!inside) continue;
        std::string relative;
        for (; it != path.end(); ++it) {
            const std::string part = Utf8Name(*it);
            if (part.empty() || part == ".") continue;
            if (!relative.empty()) relative += '\\';
            relative += part;
        }
        if (!relative.empty()) hidden.push_back(std::move(relative));
    }
    return hidden;
}

ReadOnlyFind FindReadOnly(const GameLayers& layers, std::string_view relative) {
    ReadOnlyFind found;
    for (size_t i = 0; i < layers.read_only.size(); i++) {
        const Presence presence = PresenceInLayer(layers, i, relative);
        if (presence == Presence::kNone) continue;
        if (found.presence == Presence::kNone) {
            found.presence = presence;
            found.layer = i;
        }
        if (presence == Presence::kDirectory) found.directories++;
    }
    return found;
}

std::vector<std::string> HiddenChildren(const GameLayers& layers, std::string_view relative) {
    std::vector<std::string> names;
    const std::string parent = FoldedPath(relative);
    for (const std::string& hidden : layers.hidden) {
        const std::string h = FoldedPath(hidden);
        const size_t cut = h.rfind('\\');
        const std::string h_parent = cut == std::string::npos ? std::string() : h.substr(0, cut);
        if (h.empty() || h_parent != parent) continue;
        // the name as `hidden` spells it
        std::string name(hidden);
        const size_t name_cut = name.find_last_of("\\/");
        if (name_cut != std::string::npos) name = name.substr(name_cut + 1);
        names.push_back(std::move(name));
    }
    return names;
}

bool GameFileExistsIn(const GameLayers& layers, std::string_view relative) {
    const GameSource* source = nullptr;
    return FileFolder(layers, relative, source) != nullptr;
}

std::vector<std::string> GameFolderFilesIn(const GameLayers& layers, std::string_view relative) {
    return EntriesIn(layers, relative, false);
}

std::vector<std::string> GameFolderDirsIn(const GameLayers& layers, std::string_view relative) {
    return EntriesIn(layers, relative, true);
}

std::optional<std::vector<uint8_t>> ReadGameFileIn(const GameLayers& layers, std::string_view relative) {
    const GameSource* source = nullptr;
    const std::filesystem::path* folder = FileFolder(layers, relative, source);
    if (!folder) return std::nullopt;
    if (source) return source->ReadAll(relative);
    std::ifstream in(Under(*folder, relative), std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return bytes;
}

bool CopyLayerFile(const GameLayers& layers, size_t layer, std::string_view relative,
                   const std::filesystem::path& to, std::string& error) {
    std::error_code ec;
    auto partial = to;
    partial += L".band3-copying";
    if (const GameSource* source = SourceOf(layers, layer)) {
        const std::unique_ptr<GameFile> from = source->Open(relative);
        if (!from) {
            error = "the game data has no such file";
            return false;
        }
        std::ofstream out(partial, std::ios::binary);
        std::vector<uint8_t> bytes(size_t{1} << 20);
        for (uint64_t at = 0; at < from->Size() && out;) {
            const std::optional<size_t> read = from->Read(at, bytes);
            if (!read || *read == 0) {
                out.setstate(std::ios::failbit);
                break;
            }
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(*read));
            at += *read;
        }
        out.close();
        if (!out) ec = std::make_error_code(std::errc::io_error);
    } else {
        std::filesystem::copy_file(Under(layers.read_only[layer], relative), partial,
                                   std::filesystem::copy_options::overwrite_existing, ec);
    }
    if (!ec) std::filesystem::rename(partial, to, ec);
    if (!ec) return true;
    error = ec.message();
    std::error_code ignored;
    std::filesystem::remove(partial, ignored);
    return false;
}

bool GameFileExistsIn(const std::filesystem::path& writes, const std::filesystem::path& data,
                      std::string_view relative) {
    return GameFileExistsIn(TwoFolders(writes, data), relative);
}

std::vector<std::string> GameFolderFilesIn(const std::filesystem::path& writes,
                                           const std::filesystem::path& data,
                                           std::string_view relative) {
    return GameFolderFilesIn(TwoFolders(writes, data), relative);
}

std::vector<std::string> GameFolderDirsIn(const std::filesystem::path& writes,
                                          const std::filesystem::path& data,
                                          std::string_view relative) {
    return GameFolderDirsIn(TwoFolders(writes, data), relative);
}

std::optional<std::vector<uint8_t>> ReadGameFileIn(const std::filesystem::path& writes,
                                                   const std::filesystem::path& data,
                                                   std::string_view relative) {
    return ReadGameFileIn(TwoFolders(writes, data), relative);
}

}  // namespace band3::content
