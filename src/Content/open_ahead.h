// opens files a few ahead of when they're asked for, each on a thread of its
// own: on a network share an open is mostly waiting for the answer
#pragma once
#include <cstddef>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace band3::content {

// T is what opening a file gives. Any thread.
template <typename T>
class OpenAhead {
public:
    using Opener = std::function<T(const std::filesystem::path&)>;
    explicit OpenAhead(Opener open) : open_(std::move(open)) {}

    // starts opening path, unless it's opening or open already
    void Start(const std::filesystem::path& path) {
        std::lock_guard lock(mutex_);
        if (opened_.contains(path)) return;
        std::packaged_task<T()> task([open = open_, path] { return open(path); });
        opened_.emplace(path, task.get_future());
        std::thread(std::move(task)).detach();
    }

    // path's, waiting while it's still opening, and forgets it; none when it
    // was never started
    std::optional<T> Take(const std::filesystem::path& path) {
        std::future<T> opened;
        {
            std::lock_guard lock(mutex_);
            const auto found = opened_.find(path);
            if (found == opened_.end()) return std::nullopt;
            opened = std::move(found->second);
            opened_.erase(found);
        }
        return opened.get();
    }

    // forgets the ones nobody took; those still opening close once they have
    void Clear() {
        std::lock_guard lock(mutex_);
        opened_.clear();
    }

    size_t size() const {
        std::lock_guard lock(mutex_);
        return opened_.size();
    }

private:
    const Opener open_;
    mutable std::mutex mutex_;
    std::map<std::filesystem::path, std::future<T>> opened_;
};

}
