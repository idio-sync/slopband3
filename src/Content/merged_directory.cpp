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

// each folder's children in turn, a name already listed left out, and the
// hidden names left out of the last folder's
class MergedListing final : public fs::IDirectory {
 public:
  MergedListing(std::vector<std::unique_ptr<fs::IDirectory>> folders, std::set<std::string> hidden_in_last)
      : folders_(std::move(folders)), hidden_in_last_(std::move(hidden_in_last)) {}

  std::optional<fs::FileStat> Next() override {
    while (current_ < folders_.size()) {
      const bool last = current_ + 1 == folders_.size();
      while (auto child = folders_[current_]->Next()) {
        std::string key = Folded(child->name);
        if (listed_.count(key)) continue;
        if (last && hidden_in_last_.count(key)) continue;
        listed_.insert(std::move(key));
        position_++;
        return child;
      }
      current_++;
    }
    return std::nullopt;
  }

  void Restart() override {
    for (auto& folder : folders_) folder->Restart();
    listed_.clear();
    current_ = 0;
    position_ = 0;
  }

  rex::u64 GetPosition() const override { return position_; }

 private:
  std::vector<std::unique_ptr<fs::IDirectory>> folders_;
  std::set<std::string> hidden_in_last_;
  std::set<std::string> listed_;
  size_t current_ = 0;
  rex::u64 position_ = 0;
};

class MergedFile final : public fs::IFile {
 public:
  MergedFile(std::unique_ptr<fs::IFile> first, std::vector<std::unique_ptr<fs::IFile>> others,
             std::set<std::string> hidden_in_last)
      : first_(std::move(first)), others_(std::move(others)), hidden_in_last_(std::move(hidden_in_last)) {}

  fs::FileStat GetInfo() const override { return first_->GetInfo(); }
  void Refresh() override { first_->Refresh(); }
  fs::Access GetAccess() const override { return first_->GetAccess(); }
  fs::VolumeStat GetVolume() const override { return first_->GetVolume(); }
  rex::Result<size_t> Read(std::span<rex::u8> buffer, rex::u64 offset) override {
    return first_->Read(buffer, offset);
  }
  rex::Result<size_t> Write(std::span<const rex::u8> buffer, rex::u64 offset) override {
    return first_->Write(buffer, offset);
  }
  rex::Result<void> SetLength(rex::u64 length) override { return first_->SetLength(length); }
  rex::Result<void> Flush() override { return first_->Flush(); }
  rex::Result<void> SetAttributes(fs::FileAttributes attributes) override {
    return first_->SetAttributes(attributes);
  }
  rex::Result<void> SetTimes(const fs::FileTimes& times) override { return first_->SetTimes(times); }
  void SetDeleteOnClose(bool delete_on_close) override { first_->SetDeleteOnClose(delete_on_close); }
  rex::Result<std::span<const rex::u8>> View() override { return first_->View(); }

  rex::Result<std::unique_ptr<fs::IDirectory>> List(std::string_view pattern) override {
    auto first = first_->List(pattern);
    if (!first) return first;
    std::vector<std::unique_ptr<fs::IDirectory>> folders;
    folders.push_back(std::move(*first));
    // a folder that can't be listed is left out; the hidden names stay the
    // game data's, so they apply only while it's the last listed
    bool last_listed = true;
    for (size_t i = 0; i < others_.size(); i++) {
      auto listed = others_[i]->List(pattern);
      if (!listed) {
        if (i + 1 == others_.size()) last_listed = false;
        continue;
      }
      folders.push_back(std::move(*listed));
    }
    return std::unique_ptr<fs::IDirectory>(std::make_unique<MergedListing>(
        std::move(folders), last_listed && !others_.empty() ? hidden_in_last_ : std::set<std::string>{}));
  }

 private:
  std::unique_ptr<fs::IFile> first_;
  std::vector<std::unique_ptr<fs::IFile>> others_;
  std::set<std::string> hidden_in_last_;
};

}  // namespace

std::unique_ptr<fs::IFile> MergedDirectory(std::unique_ptr<fs::IFile> writes,
                                           std::unique_ptr<fs::IFile> data) {
  std::vector<std::unique_ptr<fs::IFile>> others;
  others.push_back(std::move(data));
  return MergedDirectory(std::move(writes), std::move(others), {});
}

std::unique_ptr<fs::IFile> MergedDirectory(std::unique_ptr<fs::IFile> first,
                                           std::vector<std::unique_ptr<fs::IFile>> others,
                                           std::vector<std::string> hidden_in_last) {
  std::set<std::string> hidden;
  for (const std::string& name : hidden_in_last) hidden.insert(Folded(name));
  return std::make_unique<MergedFile>(std::move(first), std::move(others), std::move(hidden));
}

}  // namespace band3::content
