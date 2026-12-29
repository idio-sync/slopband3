#include "game_source_provider.h"

#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/filesystem/file_system_error.h>

namespace band3::content {

namespace {

namespace rfs = rex::filesystem;
using rfs::FileSystemError;

rex::Error NotFound(std::string_view path) {
    return rfs::BuildError(FileSystemError::kNotFound, std::format("the game has no '{}'", path));
}

rfs::FileStat StatOf(const GameSource::Entry& entry) {
    rfs::FileStat stat;
    stat.name = entry.name;
    if (entry.directory) {
        stat.attributes = rfs::FileAttributes::kDirectory;
    } else {
        stat.attributes = rfs::FileAttributes::kNormal | rfs::FileAttributes::kReadOnly;
        stat.size = entry.size;
    }
    return stat;
}

class Reader final : public rfs::IFileReader {
public:
    Reader(std::unique_ptr<GameFile> file, std::string name) : file_(std::move(file)), name_(std::move(name)) {}

    rex::u64 GetSize() const override { return file_->Size(); }

    rex::Result<size_t> Read(std::span<rex::u8> buffer, rex::u64 offset) override {
        const std::optional<size_t> read = file_->Read(offset, buffer);
        if (!read) {
            return rex::Err<size_t>(rfs::BuildError(FileSystemError::kIO, std::format("can't read '{}'", name_)));
        }
        return *read;
    }

private:
    std::unique_ptr<GameFile> file_;
    std::string name_;
};

class Provider final : public rfs::IFileSystemProvider {
public:
    explicit Provider(std::shared_ptr<const GameSource> source) : source_(std::move(source)) {}

    rex::Result<rfs::FileStat> Stat(std::string_view path) override {
        const auto entry = source_->Stat(path);
        if (!entry) return rex::Err<rfs::FileStat>(NotFound(path));
        return StatOf(*entry);
    }

    rex::Result<std::vector<rfs::FileStat>> List(std::string_view path) override {
        const auto folder = source_->Stat(path);
        if (!folder || !folder->directory) return rex::Err<std::vector<rfs::FileStat>>(NotFound(path));
        std::vector<rfs::FileStat> children;
        for (const GameSource::Entry& entry : source_->List(path)) children.push_back(StatOf(entry));
        return children;
    }

    rex::Result<std::unique_ptr<rfs::IFileReader>> Open(std::string_view path) override {
        auto file = source_->Open(path);
        if (!file) return rex::Err<std::unique_ptr<rfs::IFileReader>>(NotFound(path));
        return std::unique_ptr<rfs::IFileReader>(std::make_unique<Reader>(std::move(file), std::string(path)));
    }

private:
    std::shared_ptr<const GameSource> source_;
};

}  // namespace

std::shared_ptr<rex::filesystem::IFileSystemProvider> GameSourceProvider(std::shared_ptr<const GameSource> source) {
    return std::make_shared<Provider>(std::move(source));
}

}  // namespace band3::content
