#include "package_list.h"
#include <iterator>
#include <system_error>

namespace band3::content {

void PackageList::Assign(std::vector<Package> packages, std::vector<DroppedPackage> dropped) {
    by_id_.clear();
    paths_.clear();
    packages_.assign(std::make_move_iterator(packages.begin()), std::make_move_iterator(packages.end()));
    dropped_ = std::move(dropped);
    for (const Package& package : packages_) {
        by_id_[package.header.content_id] = &package;
        paths_.insert(package.path);
    }
    for (const DroppedPackage& copy : dropped_) paths_.insert(copy.path);
}

std::vector<const Package*> PackageList::Add(std::vector<Package> found) {
    std::vector<const Package*> added;
    for (Package& package : found) {
        if (!paths_.insert(package.path).second) continue;
        if (const Package* listed = Find(package.header.content_id)) {
            std::error_code ec;
            if (!std::filesystem::equivalent(package.path, listed->path, ec)) {
                dropped_.push_back({package.path, listed->path});
            }
            continue;
        }
        const Package& kept = packages_.emplace_back(std::move(package));
        by_id_[kept.header.content_id] = &kept;
        added.push_back(&kept);
    }
    return added;
}

const Package* PackageList::Find(std::string_view content_id) const {
    const auto it = by_id_.find(std::string(content_id));
    return it == by_id_.end() ? nullptr : it->second;
}

}
