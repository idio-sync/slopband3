// Dropping files on a window comes as a start, one event a file, and an end:
// this makes one drop of them. Only what src/drop_events.cpp takes from SDL.
#pragma once
#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

namespace band3::content::drop {

class DropBatch {
public:
    // files are over the window, or being dropped
    void Begin() {
        files_.clear();
        open_ = true;
    }
    // one of them, a path. Without a start, it's a drop of its own.
    std::optional<std::vector<std::filesystem::path>> File(std::filesystem::path path) {
        if (path.empty()) return std::nullopt;
        if (!open_) return std::vector{std::move(path)};
        files_.push_back(std::move(path));
        return std::nullopt;
    }
    // the drop, all its files; none when they left the window again
    std::optional<std::vector<std::filesystem::path>> Complete() {
        open_ = false;
        if (files_.empty()) return std::nullopt;
        return std::exchange(files_, {});
    }
    bool open() const { return open_; }

private:
    bool open_ = false;
    std::vector<std::filesystem::path> files_;
};

}
