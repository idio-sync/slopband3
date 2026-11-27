// Checks band3's listing of a game:\ directory that both the writes folder and
// the game data have (src/Content/merged_directory.h), over files made here.

#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <vector>

#include "src/Content/merged_directory.h"

namespace fs = rex::filesystem;

namespace {

class FakeDirectory : public fs::IDirectory {
 public:
  explicit FakeDirectory(std::vector<fs::FileStat> children) : children_(std::move(children)) {}
  std::optional<fs::FileStat> Next() override {
    if (next_ >= children_.size()) return std::nullopt;
    return children_[next_++];
  }
  void Restart() override { next_ = 0; }
  rex::u64 GetPosition() const override { return next_; }

 private:
  std::vector<fs::FileStat> children_;
  size_t next_ = 0;
};

// a directory with these children; remembers the pattern it was listed with
class FakeFile : public fs::IFile {
 public:
  explicit FakeFile(std::vector<std::string> names, std::string* pattern_seen = nullptr)
      : pattern_seen_(pattern_seen) {
    for (auto& name : names) {
      fs::FileStat stat;
      stat.name = name;
      children_.push_back(stat);
    }
  }
  fs::FileStat GetInfo() const override {
    fs::FileStat stat;
    stat.name = "writes";
    stat.attributes = fs::FileAttributes::kDirectory;
    return stat;
  }
  void Refresh() override {}
  fs::Access GetAccess() const override { return fs::Access::kReadAccess; }
  fs::VolumeStat GetVolume() const override { return {}; }
  rex::Result<size_t> Read(std::span<rex::u8>, rex::u64) override { return size_t(0); }
  rex::Result<size_t> Write(std::span<const rex::u8>, rex::u64) override { return size_t(0); }
  rex::Result<void> SetLength(rex::u64) override { return rex::Ok(); }
  rex::Result<void> Flush() override { return rex::Ok(); }
  rex::Result<void> SetAttributes(fs::FileAttributes) override { return rex::Ok(); }
  rex::Result<void> SetTimes(const fs::FileTimes&) override { return rex::Ok(); }
  void SetDeleteOnClose(bool) override {}
  rex::Result<std::unique_ptr<fs::IDirectory>> List(std::string_view pattern) override {
    if (pattern_seen_) *pattern_seen_ = std::string(pattern);
    return std::unique_ptr<fs::IDirectory>(std::make_unique<FakeDirectory>(children_));
  }
  rex::Result<std::span<const rex::u8>> View() override { return std::span<const rex::u8>(); }

 private:
  std::vector<fs::FileStat> children_;
  std::string* pattern_seen_;
};

std::vector<std::string> Names(fs::IDirectory& dir) {
  std::vector<std::string> names;
  while (auto child = dir.Next()) names.push_back(child->name);
  return names;
}

}  // namespace

TEST_CASE("MergedDirectoryListsWritesThenData") {
  std::string writes_pattern, data_pattern;
  auto merged = band3::content::MergedDirectory(
      std::make_unique<FakeFile>(std::vector<std::string>{"dx_settings.dta", "THEMES"}, &writes_pattern),
      std::make_unique<FakeFile>(std::vector<std::string>{"dx_values.dta", "Dx_Settings.dta", "themes", "ui"},
                                 &data_pattern));
  CHECK(merged->GetInfo().name == "writes");
  auto listed = merged->List("*.dta");
  REQUIRE(listed.has_value());
  CHECK(writes_pattern == "*.dta");
  CHECK(data_pattern == "*.dta");
  fs::IDirectory& dir = **listed;
  CHECK(Names(dir) == std::vector<std::string>{"dx_settings.dta", "THEMES", "dx_values.dta", "ui"});
  CHECK(dir.GetPosition() == 4);
  dir.Restart();
  CHECK(dir.GetPosition() == 0);
  CHECK(Names(dir) == std::vector<std::string>{"dx_settings.dta", "THEMES", "dx_values.dta", "ui"});
}

TEST_CASE("MergedDirectoryListsEveryLayerLeavingOutTheHiddenNames") {
  // game:\'s root with the content imports: the writes folder, two import
  // layers, then the game data, whose own imports folder isn't shown
  std::vector<std::unique_ptr<fs::IFile>> layers;
  layers.push_back(std::make_unique<FakeFile>(std::vector<std::string>{"videos", "World"}));
  layers.push_back(std::make_unique<FakeFile>(std::vector<std::string>{"char", "world"}));
  layers.push_back(std::make_unique<FakeFile>(std::vector<std::string>{"gen", "Imports", "char", "ui"}));
  auto merged = band3::content::MergedDirectory(
      std::make_unique<FakeFile>(std::vector<std::string>{"dx_settings.dta", "world"}), std::move(layers),
      {"imports"});
  auto listed = merged->List("*");
  REQUIRE(listed.has_value());
  CHECK(Names(**listed) == std::vector<std::string>{"dx_settings.dta", "world", "videos", "char", "gen", "ui"});
  // the hidden names are the last source's only: another layer's still lists
  std::vector<std::unique_ptr<fs::IFile>> data;
  data.push_back(std::make_unique<FakeFile>(std::vector<std::string>{"imports", "ui"}));
  auto plain = band3::content::MergedDirectory(
      std::make_unique<FakeFile>(std::vector<std::string>{"Imports"}), std::move(data), {"imports"});
  auto plain_listed = plain->List("*");
  REQUIRE(plain_listed.has_value());
  CHECK(Names(**plain_listed) == std::vector<std::string>{"Imports", "ui"});
}
