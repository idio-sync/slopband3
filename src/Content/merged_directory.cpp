#include "merged_directory.h"

#include <cctype>
#include <set>
#include <string>

namespace band3::content {

namespace fs = rex::filesystem;

namespace {

std::string Folded(std::string_view name) {
  std::string folded(name);
  for (char& c : folded) c = char(std::tolower(static_cast<unsigned char>(c)));
  return folded;
}

// the writes folder's children, then the game data's not already listed
class MergedListing final : public fs::IDirectory {
 public:
  MergedListing(std::unique_ptr<fs::IDirectory> writes, std::unique_ptr<fs::IDirectory> data)
      : writes_(std::move(writes)), data_(std::move(data)) {}

  std::optional<fs::FileStat> Next() override {
    if (!data_phase_) {
      if (auto child = writes_->Next()) {
        listed_.insert(Folded(child->name));
        position_++;
        return child;
      }
      data_phase_ = true;
    }
    while (auto child = data_->Next()) {
      if (listed_.count(Folded(child->name))) continue;
      position_++;
      return child;
    }
    return std::nullopt;
  }

  void Restart() override {
    writes_->Restart();
    data_->Restart();
    listed_.clear();
    data_phase_ = false;
    position_ = 0;
  }

  rex::u64 GetPosition() const override { return position_; }

 private:
  std::unique_ptr<fs::IDirectory> writes_;
  std::unique_ptr<fs::IDirectory> data_;
  std::set<std::string> listed_;
  bool data_phase_ = false;
  rex::u64 position_ = 0;
};

class MergedFile final : public fs::IFile {
 public:
  MergedFile(std::unique_ptr<fs::IFile> writes, std::unique_ptr<fs::IFile> data)
      : writes_(std::move(writes)), data_(std::move(data)) {}

  fs::FileStat GetInfo() const override { return writes_->GetInfo(); }
  void Refresh() override { writes_->Refresh(); }
  fs::Access GetAccess() const override { return writes_->GetAccess(); }
  fs::VolumeStat GetVolume() const override { return writes_->GetVolume(); }
  rex::Result<size_t> Read(std::span<rex::u8> buffer, rex::u64 offset) override {
    return writes_->Read(buffer, offset);
  }
  rex::Result<size_t> Write(std::span<const rex::u8> buffer, rex::u64 offset) override {
    return writes_->Write(buffer, offset);
  }
  rex::Result<void> SetLength(rex::u64 length) override { return writes_->SetLength(length); }
  rex::Result<void> Flush() override { return writes_->Flush(); }
  rex::Result<void> SetAttributes(fs::FileAttributes attributes) override {
    return writes_->SetAttributes(attributes);
  }
  rex::Result<void> SetTimes(const fs::FileTimes& times) override { return writes_->SetTimes(times); }
  void SetDeleteOnClose(bool delete_on_close) override { writes_->SetDeleteOnClose(delete_on_close); }
  rex::Result<std::span<const rex::u8>> View() override { return writes_->View(); }

  rex::Result<std::unique_ptr<fs::IDirectory>> List(std::string_view pattern) override {
    auto writes = writes_->List(pattern);
    if (!writes) return writes;
    auto data = data_->List(pattern);
    if (!data) return writes;
    return std::unique_ptr<fs::IDirectory>(
        std::make_unique<MergedListing>(std::move(*writes), std::move(*data)));
  }

 private:
  std::unique_ptr<fs::IFile> writes_;
  std::unique_ptr<fs::IFile> data_;
};

}  // namespace

std::unique_ptr<fs::IFile> MergedDirectory(std::unique_ptr<fs::IFile> writes,
                                           std::unique_ptr<fs::IFile> data) {
  return std::make_unique<MergedFile>(std::move(writes), std::move(data));
}

}  // namespace band3::content
