#pragma once
#include <deque>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "package_scan.h"

namespace band3::content {

// The packages band3 lists for the game (live_content.h), one per content ID,
// and the copies of them it leaves out: the scan's, then those added since.
// Not safe on several threads by itself: live_content.cpp's lock is held.
class PackageList {
public:
    // the scan's packages and the copies it left out, in place of any before
    void Assign(std::vector<Package> packages, std::vector<DroppedPackage> dropped);

    // whether this file is in already, listed or left out, so it needn't be read
    bool Knows(const std::filesystem::path& path) const { return paths_.contains(path); }

    // Packages read since the scan: the ones listed now. Files known already
    // are skipped, as two threads may have read the same new file at once. One
    // whose content ID is listed is left out as a copy, unless it's the listed
    // file itself by another path (folders that overlap through a link).
    std::vector<const Package*> Add(std::vector<Package> found);

    // the package with this content ID (upper-case hex), or nullptr
    const Package* Find(std::string_view content_id) const;

    // only ever added to after Assign, so pointers to them stay good
    const std::deque<Package>& packages() const { return packages_; }
    const std::vector<DroppedPackage>& dropped() const { return dropped_; }

private:
    std::deque<Package> packages_;
    std::unordered_map<std::string, const Package*> by_id_;
    std::set<std::filesystem::path> paths_;  // the packages' files, and the copies'
    std::vector<DroppedPackage> dropped_;
};

}
