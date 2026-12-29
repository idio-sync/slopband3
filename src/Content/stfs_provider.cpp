#include "stfs_provider.h"

#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/chrono.h>
#include <rex/filesystem/file_system_error.h>

#include "stfs_reader.h"

namespace band3::content {

namespace {

namespace fs = rex::filesystem;
using fs::FileSystemError;

// the key a path is found by: the package's names, ASCII lowercase
std::string Key(std::string_view path) {
    std::string key(path);
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return key;
}

rex::Error NotFound(std::string_view path) {
    return fs::BuildError(FileSystemError::kNotFound, std::format("'{}' isn't in the package", path));
}

// one file or folder of the package
struct Item {
    const StfsReader::Node* node = nullptr;  // null for the root
    std::vector<const StfsReader::Node*> children;
    // the file's blocks, found at its first read
    std::mutex mutex;
    bool looked = false;
    std::optional<StfsReader::Blocks> blocks;
};

// what an open file shares with the tree, so it can outlive it
struct Tree {
    std::unique_ptr<StfsReader> reader;
    std::unordered_map<std::string, Item> items;  // by Key
};

fs::FileStat StatOf(const StfsReader::Node* node) {
    fs::FileStat stat;
    if (!node) {
        stat.attributes = fs::FileAttributes::kDirectory;
        return stat;
    }
    stat.name = node->name;
    stat.create_time = rex::DecodeFATTimestamp(node->create_date, node->create_time);
    stat.write_time = rex::DecodeFATTimestamp(node->modified_date, node->modified_time);
    stat.access_time = stat.write_time;
    if (node->directory) {
        stat.attributes = fs::FileAttributes::kDirectory;
    } else {
        stat.attributes = fs::FileAttributes::kNormal | fs::FileAttributes::kReadOnly;
        stat.size = node->length;
    }
    return stat;
}

class PackageFileReader final : public fs::IFileReader {
public:
    PackageFileReader(std::shared_ptr<Tree> tree, Item& item) : tree_(std::move(tree)), item_(item) {}

    rex::u64 GetSize() const override { return item_.node->length; }

    rex::Result<size_t> Read(std::span<rex::u8> buffer, rex::u64 offset) override {
        const StfsReader::Blocks* blocks = Blocks();
        if (!blocks) {
            return rex::Err<size_t>(fs::BuildError(
                FileSystemError::kCorrupt, std::format("the blocks of '{}' are damaged", item_.node->name)));
        }
        size_t got = 0;
        if (!tree_->reader->Read(*blocks, item_.node->length, offset, buffer, &got)) {
            return rex::Err<size_t>(
                fs::BuildError(FileSystemError::kIO, std::format("can't read '{}'", item_.node->name)));
        }
        return got;
    }

private:
    const StfsReader::Blocks* Blocks() {
        std::lock_guard lock(item_.mutex);
        if (!item_.looked) {
            item_.looked = true;
            StfsReader::Blocks found;
            if (tree_->reader->FileBlocks(*item_.node, &found)) item_.blocks = std::move(found);
        }
        return item_.blocks ? &*item_.blocks : nullptr;
    }

    std::shared_ptr<Tree> tree_;
    Item& item_;  // tree_'s
};

class StfsProvider final : public fs::IFileSystemProvider {
public:
    explicit StfsProvider(std::unique_ptr<StfsReader> reader) : tree_(std::make_shared<Tree>()) {
        tree_->reader = std::move(reader);
        Item& root = tree_->items[""];
        // a folder comes before what's in it in the table, which names it by its place
        std::unordered_map<uint32_t, std::string> folders;
        for (const StfsReader::Node& node : tree_->reader->nodes()) {
            std::string path = Key(node.name);
            Item* parent = &root;
            if (node.parent != StfsReader::kNoParent) {
                const auto it = folders.find(node.parent);
                if (it == folders.end()) continue;  // in no folder the table has
                path = it->second + "\\" + path;
                parent = &tree_->items[it->second];
            }
            const auto [item, added] = tree_->items.try_emplace(path);
            if (!added) continue;  // a name the folder already has
            item->second.node = &node;
            parent->children.push_back(&node);
            if (node.directory) folders[node.index] = std::move(path);
        }
    }

    rex::Result<fs::FileStat> Stat(std::string_view path) override {
        const Item* item = Find(path);
        if (!item) return rex::Err<fs::FileStat>(NotFound(path));
        return StatOf(item->node);
    }

    rex::Result<std::vector<fs::FileStat>> List(std::string_view path) override {
        const Item* item = Find(path);
        if (!item) return rex::Err<std::vector<fs::FileStat>>(NotFound(path));
        std::vector<fs::FileStat> children;
        children.reserve(item->children.size());
        for (const StfsReader::Node* node : item->children) children.push_back(StatOf(node));
        return children;
    }

    rex::Result<std::unique_ptr<fs::IFileReader>> Open(std::string_view path) override {
        Item* item = Find(path);
        if (!item) return rex::Err<std::unique_ptr<fs::IFileReader>>(NotFound(path));
        if (!item->node || item->node->directory) {
            return rex::Err<std::unique_ptr<fs::IFileReader>>(
                fs::BuildError(FileSystemError::kIsDirectory, std::format("'{}' is a folder", path)));
        }
        return std::unique_ptr<fs::IFileReader>(std::make_unique<PackageFileReader>(tree_, *item));
    }

private:
    Item* Find(std::string_view path) {
        const auto it = tree_->items.find(Key(path));
        return it == tree_->items.end() ? nullptr : &it->second;
    }

    std::shared_ptr<Tree> tree_;
};

}  // namespace

std::shared_ptr<rex::filesystem::IFileSystemProvider> OpenStfsProvider(const std::filesystem::path& path,
                                                                       std::string* error) {
    auto reader = StfsReader::Open(path, error);
    if (!reader) return nullptr;
    return std::make_shared<StfsProvider>(std::move(reader));
}

}  // namespace band3::content
