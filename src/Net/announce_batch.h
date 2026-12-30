// tells of finished files soon, but not more often than a gap apart
#pragma once
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace band3 {

// A file added is told of straight away when nothing was in the last `gap`,
// and otherwise once that's over, with those added meanwhile. Telling happens
// on a thread of its own, one at a time, whatever adds the files is doing. Any
// thread.
class AnnounceBatch {
public:
    using Files = std::vector<std::filesystem::path>;
    using Tell = std::function<void(const Files&)>;

    AnnounceBatch(std::chrono::milliseconds gap, Tell tell)
        : state_(std::make_shared<State>(gap, std::move(tell))) {}

    void Add(std::filesystem::path file) {
        std::lock_guard lock(state_->mutex);
        state_->waiting.push_back(std::move(file));
        if (state_->running) return;
        state_->running = true;
        std::thread(Run, state_).detach();
    }

    // tells of what's waiting without waiting out the gap: no more is coming
    void Flush() {
        std::lock_guard lock(state_->mutex);
        if (state_->waiting.empty()) return;
        state_->flush = true;
        state_->cv.notify_all();
    }

private:
    using Clock = std::chrono::steady_clock;

    struct State {
        State(std::chrono::milliseconds gap, Tell tell) : gap(gap), tell(std::move(tell)) {}
        const std::chrono::milliseconds gap;
        const Tell tell;
        std::mutex mutex;
        std::condition_variable cv;
        Files waiting;
        bool flush = false;
        bool running = false;  // the telling thread
        std::optional<Clock::time_point> last;
    };

    // shares the state, so it can outlive the batch
    static void Run(const std::shared_ptr<State>& state) {
        std::unique_lock lock(state->mutex);
        while (!state->waiting.empty()) {
            if (state->last) state->cv.wait_until(lock, *state->last + state->gap, [&] { return state->flush; });
            state->flush = false;
            const Files files = std::exchange(state->waiting, {});
            lock.unlock();
            state->tell(files);
            lock.lock();
            state->last = Clock::now();
        }
        state->running = false;
    }

    const std::shared_ptr<State> state_;
};

}
