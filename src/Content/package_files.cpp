#include "package_files.h"

#include <cctype>
#include <unordered_map>
#include <vector>

#include "stfs_reader.h"

namespace band3::content {

namespace {

// the key a path is found by: lowercase, folders split by backslashes
std::string Key(std::string_view path) {
    std::string key;
    key.reserve(path.size());
    for (char c : path) {
        key.push_back(c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return key;
}

}  // namespace

PackageFiles::PackageFiles(std::unique_ptr<StfsReader> reader) : reader_(std::move(reader)) {
    // a folder comes before what's in it in the table, which names it by its place
    const std::vector<StfsReader::Node>& nodes = reader_->nodes();
    std::unordered_map<uint32_t, std::string> folders;
    for (size_t i = 0; i < nodes.size(); i++) {
        const StfsReader::Node& node = nodes[i];
        std::string path = Key(node.name);
        if (node.parent != StfsReader::kNoParent) {
            const auto it = folders.find(node.parent);
            if (it == folders.end()) continue;  // in no folder the table has
            path = it->second + "\\" + path;
        }
        if (node.directory) {
            folders[node.index] = path;
        } else {
            files_.emplace(std::move(path), i);
        }
    }
}

PackageFiles::~PackageFiles() = default;

std::unique_ptr<PackageFiles> PackageFiles::Open(const std::filesystem::path& path) {
    std::string why;
    auto reader = StfsReader::Open(path, &why);
    if (!reader) return nullptr;
    return std::unique_ptr<PackageFiles>(new PackageFiles(std::move(reader)));
}

std::unique_ptr<PackageFiles> PackageFiles::Open(std::vector<uint8_t> package) {
    auto reader = StfsReader::Open(std::move(package), nullptr);
    if (!reader) return nullptr;
    return std::unique_ptr<PackageFiles>(new PackageFiles(std::move(reader)));
}

std::optional<uint64_t> PackageFiles::Size(std::string_view path) const {
    const auto it = files_.find(Key(path));
    if (it == files_.end()) return std::nullopt;
    return reader_->nodes()[it->second].length;
}

bool PackageFiles::Read(std::string_view path, uint64_t offset, std::span<uint8_t> out) {
    const auto it = files_.find(Key(path));
    if (it == files_.end()) return false;
    const StfsReader::Node& node = reader_->nodes()[it->second];
    if (offset > node.length || out.size() > node.length - offset) return false;
    StfsReader::Blocks blocks;
    if (!reader_->FileBlocks(node, &blocks)) return false;
    size_t got = 0;
    return reader_->Read(blocks, node.length, offset, out, &got) && got == out.size();
}

}  // namespace band3::content
