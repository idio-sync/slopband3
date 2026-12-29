#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace band3::render {

// `descs` with the first of each kind (`kind_of` equal) before the rest, each
// part in its order. A driver compiles a shader once for the pipelines that
// differ only in state its registers hold (culling, depth), the slow part (0.2
// to 0.5 s for mesh.hlsl's PSMain on the R9700), and has the others from its
// cache: made next to each other on several threads they'd all wait for, or
// repeat, the one compile.
template <typename Desc, typename KindOf>
std::vector<Desc> KindsFirst(const std::vector<Desc>& descs, KindOf kind_of) {
    std::vector<Desc> first, rest;
    std::unordered_set<int> seen;
    for (const Desc& d : descs) (seen.insert(kind_of(d)).second ? first : rest).push_back(d);
    first.insert(first.end(), rest.begin(), rest.end());
    return first;
}

// The native renderer's GPU pipelines by their descriptions' keys, made ahead
// on threads of their own while frames draw. It makes about 3,100 of them.
// With the driver's shader cache filled that takes a second or three; the
// first time on a computer (or after a driver update) the driver compiles
// each, which took over a minute, and froze the window for as long while the
// UI thread made them.
//
// A frame that needs one before its turn makes it itself (Get), or waits for
// the thread that's making it; one it can do without (IfMade: a faster shader
// for the same picture) it draws without until it's there.
//
// `Pipeline` is a pointer, or in the tests a number: its zero is one that
// couldn't be made, kept so it isn't tried again. `Desc` has an int Key().
//
// One thread at a time calls Start, Get, IfMade, Stop and Clear (gpu_view.cpp
// under its mutex); any thread Wait and Making. With nothing being made ahead
// only that one thread touches the map, so Get takes no lock.
template <typename Pipeline, typename Desc>
class PipelineCache {
 public:
    // makes one, on any thread, several at once
    using Make = std::function<Pipeline(const Desc&)>;
    // what became of a batch, once all of it is made
    struct Made {
        size_t ahead = 0;   // by the threads
        size_t needed = 0;  // by a frame that needed it first, or waited for it
        double needed_ms = 0;
        double ms = 0;
    };
    using Done = std::function<void(const Made&)>;
    // how Get came by a pipeline that wasn't there
    struct Miss {
        bool made = false, waited = false;
        double ms = 0;
    };

    explicit PipelineCache(Make make) : make_(std::move(make)) {}
    ~PipelineCache() { Stop(); }
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    // Makes `descs` in order on `threads` threads, skipping what's there.
    // While others are still being made they're added behind those, for the
    // threads there are. `on_thread` runs first on each thread; `done` on the
    // last one, not if stopped.
    void Start(std::vector<Desc> descs, unsigned threads, std::function<void()> on_thread = {},
               Done done = {}) {
        if (descs.empty()) return;
        {
            std::lock_guard lock(mutex_);
            queue_.insert(queue_.end(), descs.begin(), descs.end());
            if (making_) return;
        }
        // the last batch's have nothing left to do
        Join();
        made_ = {};
        start_ = Clock::now();
        done_ = std::move(done);
        running_ = std::max(1u, threads);
        making_ = true;
        for (unsigned t = 0, n = running_; t < n; t++)
            threads_.emplace_back([this, on_thread] {
                if (on_thread) on_thread();
                Run();
            });
    }

    // the pipeline, made now if it isn't there; `miss` says so if it wasn't
    Pipeline Get(const Desc& desc, Miss* miss = nullptr) {
        const int key = desc.Key();
        std::unique_lock lock(mutex_, std::defer_lock);
        if (making_) lock.lock();
        auto [it, added] = pipelines_.try_emplace(key);
        // (a node's address holds through other keys' inserts)
        Entry& e = it->second;
        if (e.made) return e.pipeline;
        const auto start = Clock::now();
        if (added) {
            if (lock.owns_lock()) lock.unlock();
            const Pipeline p = make_(desc);
            lock.lock();
            e.pipeline = p;
            e.made = true;
        } else {
            changed_.wait(lock, [&] { return e.made; });
        }
        const double ms = Ms(start, Clock::now());
        made_.needed++;
        made_.needed_ms += ms;
        if (miss) *miss = {added, !added, ms};
        return e.pipeline;
    }

    // the pipeline if it's made; zero while its turn is still to come. With
    // nothing being made ahead, Get.
    Pipeline IfMade(const Desc& desc, Miss* miss = nullptr) {
        if (making_) {
            std::lock_guard lock(mutex_);
            if (auto it = pipelines_.find(desc.Key()); it != pipelines_.end() && it->second.made)
                return it->second.pipeline;
            // (unless the last was made since)
            if (making_) return Pipeline{};
        }
        return Get(desc, miss);
    }

    // whether some are still being made ahead
    bool Making() const { return making_; }

    // until all are made, or Stop
    void Wait() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return !making_; });
    }

    // Lets the threads finish what each is making and leaves the rest
    void Stop() {
        {
            std::lock_guard lock(mutex_);
            queue_.clear();
            stopping_ = true;
        }
        Join();
        std::lock_guard lock(mutex_);
        stopping_ = false;
    }

    // hands each pipeline to `release` and forgets it; stopped first
    void Clear(const std::function<void(Pipeline)>& release) {
        Stop();
        for (auto& [key, e] : pipelines_)
            if (e.pipeline != Pipeline{}) release(e.pipeline);
        pipelines_.clear();
    }

    // those there or being made
    size_t Size() const {
        std::lock_guard lock(mutex_);
        return pipelines_.size();
    }

 private:
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Pipeline pipeline{};
        bool made = false;  // else someone is making it
    };

    static double Ms(Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration<double, std::milli>(to - from).count();
    }

    void Run() {
        std::unique_lock lock(mutex_);
        while (!queue_.empty()) {
            const Desc desc = queue_.front();
            queue_.pop_front();
            auto [it, added] = pipelines_.try_emplace(desc.Key());
            // there, or a frame's making it
            if (!added) continue;
            Entry& e = it->second;
            lock.unlock();
            const Pipeline p = make_(desc);
            lock.lock();
            e.pipeline = p;
            e.made = true;
            made_.ahead++;
            changed_.notify_all();
        }
        // the last one out: none are being made on these threads
        if (--running_) return;
        made_.ms = Ms(start_, Clock::now());
        const Made made = made_;
        const Done done = stopping_ ? Done{} : done_;
        making_ = false;
        lock.unlock();
        changed_.notify_all();
        if (done) done(made);
    }

    void Join() {
        for (std::thread& t : threads_) t.join();
        threads_.clear();
    }

    const Make make_;
    mutable std::mutex mutex_;
    // a pipeline made, or making_ over
    std::condition_variable changed_;
    std::unordered_map<int, Entry> pipelines_;
    std::deque<Desc> queue_;
    std::vector<std::thread> threads_;
    // threads yet to run out of queue_; making_ until the last has
    unsigned running_ = 0;
    std::atomic<bool> making_{false};
    bool stopping_ = false;
    Made made_;
    Clock::time_point start_{};
    Done done_;
};

}  // namespace band3::render
