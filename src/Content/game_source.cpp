#include "game_source.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <mutex>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "src/text_encoding.h"

namespace band3::content {

namespace fs = std::filesystem;

namespace {

// ASCII lowercase, as the console's file systems compare names
std::string Folded(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return out;
}

// the parts of a path, UTF-8, with no empty or `.` ones; nullopt for a path
// with a part that would leave the folder or name another drive or stream
std::optional<std::vector<std::string>> Parts(std::string_view path) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = start;
        while (end < path.size() && path[end] != '\\' && path[end] != '/') end++;
        const std::string_view part = path.substr(start, end - start);
        if (part == ".." || part.find(':') != std::string_view::npos) return std::nullopt;
        if (!part.empty() && part != ".") parts.push_back(text::AsUtf8(part));
        start = end + 1;
    }
    return parts;
}

std::string Key(const std::vector<std::string>& parts, size_t count) {
    std::string key;
    for (size_t i = 0; i < count; i++) {
        if (i) key += '\\';
        key += Folded(parts[i]);
    }
    return key;
}

std::string Utf8Name(const fs::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

// `in`'s bytes at `offset` into `out`; false when they can't all be read
bool ReadAt(std::ifstream& in, uint64_t offset, std::span<uint8_t> out) {
    in.clear();
    return in.seekg(std::streamoff(offset)) &&
           in.read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size()));
}

class HostFile final : public GameFile {
public:
    HostFile(std::ifstream in, uint64_t size) : in_(std::move(in)), size_(size) {}
    uint64_t Size() const override { return size_; }
    std::optional<size_t> Read(uint64_t offset, std::span<uint8_t> out) override {
        if (offset >= size_ || out.empty()) return 0;
        const size_t n = size_t(std::min<uint64_t>(out.size(), size_ - offset));
        std::lock_guard lock(mutex_);
        if (!ReadAt(in_, offset, out.first(n))) return std::nullopt;
        return n;
    }

private:
    std::mutex mutex_;
    std::ifstream in_;
    uint64_t size_;
};

class Folder final : public GameSource {
public:
    explicit Folder(fs::path root) : root_(std::move(root)) {}

    std::optional<Entry> Stat(std::string_view path) const override {
        const auto found = Find(path);
        if (!found) return std::nullopt;
        std::error_code ec;
        Entry entry;
        if (*found != root_) entry.name = Utf8Name(*found);
        const auto status = fs::status(*found, ec);
        if (ec) return std::nullopt;
        entry.directory = fs::is_directory(status);
        if (!entry.directory) {
            entry.size = fs::file_size(*found, ec);
            if (ec) return std::nullopt;
        }
        return entry;
    }

    std::vector<Entry> List(std::string_view path) const override {
        std::vector<Entry> out;
        const auto found = Find(path);
        if (!found) return out;
        std::error_code ec;
        fs::directory_iterator it(*found, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::error_code entry_ec;
            Entry entry;
            entry.name = Utf8Name(it->path());
            entry.directory = it->is_directory(entry_ec);
            if (!entry.directory) {
                if (!it->is_regular_file(entry_ec)) continue;
                entry.size = it->file_size(entry_ec);
                if (entry_ec) continue;
            }
            out.push_back(std::move(entry));
        }
        return out;
    }

    std::unique_ptr<GameFile> Open(std::string_view path) const override {
        const auto found = Find(path);
        std::error_code ec;
        if (!found || !fs::is_regular_file(*found, ec)) return nullptr;
        const uintmax_t size = fs::file_size(*found, ec);
        if (ec) return nullptr;
        std::ifstream in(*found, std::ios::binary);
        if (!in) return nullptr;
        return std::make_unique<HostFile>(std::move(in), size);
    }

private:
    // the host path of what's at `path`: as it's spelled, or (a file system
    // that minds case) by its name in another case
    std::optional<fs::path> Find(std::string_view path) const {
        const auto parts = Parts(path);
        if (!parts || root_.empty()) return std::nullopt;
        std::error_code ec;
        fs::path at = root_;
        if (!fs::exists(at, ec)) return std::nullopt;
        for (const std::string& part : *parts) {
            const fs::path exact = at / fs::path(std::u8string(part.begin(), part.end()));
            if (fs::exists(exact, ec)) {
                at = exact;
                continue;
            }
            const std::string want = Folded(part);
            bool found = false;
            fs::directory_iterator it(at, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
                if (Folded(Utf8Name(it->path())) != want) continue;
                at = it->path();
                found = true;
                break;
            }
            if (!found) return std::nullopt;
        }
        return at;
    }

    fs::path root_;
};

class Layered final : public GameSource {
public:
    Layered(std::shared_ptr<const GameSource> top, std::shared_ptr<const GameSource> base)
        : top_(std::move(top)), base_(std::move(base)) {}

    std::optional<Entry> Stat(std::string_view path) const override {
        if (auto entry = top_->Stat(path)) return entry;
        return base_->Stat(path);
    }

    std::vector<Entry> List(std::string_view path) const override {
        const auto top = top_->Stat(path);
        // a file of top's hides a folder of base's
        if (top && !top->directory) return {};
        std::vector<Entry> out = top_->List(path);
        std::vector<std::string> names;
        for (const Entry& entry : out) names.push_back(Folded(entry.name));
        for (Entry& entry : base_->List(path)) {
            if (std::find(names.begin(), names.end(), Folded(entry.name)) != names.end()) continue;
            out.push_back(std::move(entry));
        }
        return out;
    }

    std::unique_ptr<GameFile> Open(std::string_view path) const override {
        return top_->Stat(path) ? top_->Open(path) : base_->Open(path);
    }

private:
    std::shared_ptr<const GameSource> top_, base_;
};

// a disc image's table, shared with its open files, which may outlive it
struct Image {
    struct Item {
        GameSource::Entry entry;
        std::vector<Extent> extents;
        std::vector<uint64_t> starts;  // where in the file each extent starts
        std::vector<std::string> children;  // their keys
    };
    std::vector<fs::path> data_files;
    std::unordered_map<std::string, Item> items;  // by Key
};

class ImageFile final : public GameFile {
public:
    ImageFile(std::shared_ptr<const Image> image, const Image::Item& item)
        : image_(std::move(image)), item_(item) {}

    uint64_t Size() const override { return item_.entry.size; }

    std::optional<size_t> Read(uint64_t offset, std::span<uint8_t> out) override {
        if (offset >= item_.entry.size || out.empty()) return 0;
        if (!item_.entry.complete) return std::nullopt;
        const size_t n = size_t(std::min<uint64_t>(out.size(), item_.entry.size - offset));
        std::lock_guard lock(mutex_);
        // the extent `offset` is in: the last one starting at or before it
        size_t at = size_t(std::upper_bound(item_.starts.begin(), item_.starts.end(), offset) -
                           item_.starts.begin()) - 1;
        size_t done = 0;
        for (; done < n && at < item_.extents.size(); at++) {
            const Extent& extent = item_.extents[at];
            const uint64_t skip = offset + done - item_.starts[at];
            const size_t piece = size_t(std::min<uint64_t>(extent.length - skip, n - done));
            std::ifstream* in = Data(extent.file);
            if (!in || !ReadAt(*in, extent.offset + skip, out.subspan(done, piece))) return std::nullopt;
            done += piece;
        }
        if (done < n) return std::nullopt;
        return n;
    }

private:
    // a data file, opened at the first read of it and kept
    std::ifstream* Data(uint32_t index) {
        auto it = open_.find(index);
        if (it == open_.end()) {
            std::ifstream in(image_->data_files[index], std::ios::binary);
            if (!in) return nullptr;
            it = open_.emplace(index, std::move(in)).first;
        }
        return &it->second;
    }

    std::shared_ptr<const Image> image_;
    const Image::Item& item_;  // image_'s
    std::mutex mutex_;
    std::map<uint32_t, std::ifstream> open_;
};

class DiscImage final : public GameSource {
public:
    DiscImage(std::vector<fs::path> data_files, std::vector<ImageEntry> entries) {
        std::vector<uint64_t> sizes;
        for (const fs::path& file : data_files) {
            std::error_code ec;
            const uintmax_t size = fs::file_size(file, ec);
            sizes.push_back(ec ? 0 : size);
        }
        image_->data_files = std::move(data_files);
        image_->items[""].entry.directory = true;
        for (ImageEntry& from : entries) {
            const auto parts = Parts(from.path);
            if (!parts || parts->empty()) continue;
            Image::Item& item = Add(*parts, from.directory);
            if (from.directory || item.entry.directory) continue;
            item.entry.size = from.size;
            item.extents.clear();
            uint64_t covered = 0;
            for (const Extent& extent : from.extents) {
                if (extent.length == 0) continue;
                // only as much of it as the file has: an image rounds a file up to its blocks
                const uint64_t length = std::min(extent.length, from.size - covered);
                if (length == 0) break;
                if (extent.file >= sizes.size() || extent.offset > sizes[extent.file] ||
                    length > sizes[extent.file] - extent.offset) {
                    item.entry.complete = false;
                }
                item.starts.push_back(covered);
                item.extents.push_back({extent.file, extent.offset, length});
                covered += length;
            }
            if (covered < from.size) item.entry.complete = false;
        }
    }

    std::optional<Entry> Stat(std::string_view path) const override {
        const Image::Item* item = Find(path);
        if (!item) return std::nullopt;
        return item->entry;
    }

    std::vector<Entry> List(std::string_view path) const override {
        std::vector<Entry> out;
        const Image::Item* item = Find(path);
        if (!item) return out;
        for (const std::string& child : item->children) out.push_back(image_->items.at(child).entry);
        return out;
    }

    std::unique_ptr<GameFile> Open(std::string_view path) const override {
        const Image::Item* item = Find(path);
        if (!item || item->entry.directory) return nullptr;
        return std::make_unique<ImageFile>(image_, *item);
    }

private:
    const Image::Item* Find(std::string_view path) const {
        const auto parts = Parts(path);
        if (!parts) return nullptr;
        const auto it = image_->items.find(Key(*parts, parts->size()));
        return it == image_->items.end() ? nullptr : &it->second;
    }

    // the item at `parts`, with the folders it's in
    Image::Item& Add(const std::vector<std::string>& parts, bool directory) {
        std::string parent;
        for (size_t i = 0; i < parts.size(); i++) {
            std::string key = Key(parts, i + 1);
            const auto [it, added] = image_->items.try_emplace(key);
            if (added) {
                it->second.entry.name = parts[i];
                it->second.entry.directory = i + 1 < parts.size() || directory;
                image_->items.at(parent).children.push_back(key);
            }
            parent = std::move(key);
        }
        return image_->items.at(parent);
    }

    std::shared_ptr<Image> image_ = std::make_shared<Image>();
};

}  // namespace

bool GameSource::HasFile(std::string_view path) const {
    const auto entry = Stat(path);
    return entry && !entry->directory;
}

std::optional<std::vector<uint8_t>> GameSource::ReadAll(std::string_view path, uint64_t max) const {
    const auto file = Open(path);
    if (!file || file->Size() > max) return std::nullopt;
    std::vector<uint8_t> out(size_t(file->Size()));
    if (file->Read(0, out) != out.size()) return std::nullopt;
    return out;
}

std::shared_ptr<const GameSource> FolderSource(fs::path folder) {
    return std::make_shared<Folder>(std::move(folder));
}

std::shared_ptr<const GameSource> LayeredSource(std::shared_ptr<const GameSource> top,
                                                std::shared_ptr<const GameSource> base) {
    return std::make_shared<Layered>(std::move(top), std::move(base));
}

std::shared_ptr<const GameSource> ExtentSource(std::vector<fs::path> data_files,
                                               std::vector<ImageEntry> entries) {
    return std::make_shared<DiscImage>(std::move(data_files), std::move(entries));
}

}  // namespace band3::content
