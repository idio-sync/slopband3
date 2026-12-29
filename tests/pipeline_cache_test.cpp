// Checks src/Render/pipeline_cache.h, the native renderer's pipelines: made
// ahead on threads of their own in the order given, each once; one a frame
// needs before its turn is made at once, or waited for while a thread makes
// it; one a frame can do without is never waited for; and stopping early
// leaves the rest unmade.

#include <doctest/doctest.h>
#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "src/Render/pipeline_cache.h"

using namespace band3::render;

namespace {

struct Desc {
    int key = 0;
    int Key() const { return key; }
};

std::vector<Desc> Range(int from, int to) {
    std::vector<Desc> out;
    for (int k = from; k < to; k++) out.push_back({k});
    return out;
}

// Makes 1000 + key, counting each, and holds the keys in `held` until Open()
struct Maker {
    std::mutex mutex;
    std::map<int, int> times;
    std::vector<int> order;
    std::map<int, std::shared_future<void>> held;
    std::map<int, std::promise<void>> started;

    int operator()(const Desc& d) {
        std::shared_future<void> hold;
        {
            std::lock_guard lock(mutex);
            times[d.key]++;
            order.push_back(d.key);
            if (auto it = held.find(d.key); it != held.end()) hold = it->second;
            if (auto it = started.find(d.key); it != started.end()) it->second.set_value();
        }
        if (hold.valid()) hold.wait();
        return 1000 + d.key;
    }
    int Times(int key) {
        std::lock_guard lock(mutex);
        return times[key];
    }
};

using Cache = PipelineCache<int, Desc>;

}  // namespace

TEST_CASE("pipelines are made ahead once each, on other threads") {
    Maker maker;
    Cache cache([&](const Desc& d) { return maker(d); });
    std::atomic<int> threads{0}, done{0};
    cache.Start(Range(0, 200), 4, [&] { threads++; },
                [&](const Cache::Made& made) { done = int(made.ahead); });
    cache.Wait();
    CHECK_FALSE(cache.Making());
    CHECK(cache.Size() == 200);
    for (int k = 0; k < 200; k++) {
        CHECK(cache.Get({k}) == 1000 + k);
        CHECK(maker.Times(k) == 1);
    }
    cache.Stop();
    CHECK(threads == 4);
    CHECK(done == 200);
}

TEST_CASE("one of each kind goes before the rest, in order") {
    const std::vector<Desc> sorted =
        KindsFirst(std::vector<Desc>{{10}, {11}, {12}, {20}, {21}, {30}, {13}},
                   [](const Desc& d) { return d.key / 10; });
    std::vector<int> keys;
    for (const Desc& d : sorted) keys.push_back(d.key);
    CHECK(keys == std::vector<int>{10, 20, 30, 11, 12, 21, 13});
}

TEST_CASE("one thread makes them in the order given") {
    Maker maker;
    Cache cache([&](const Desc& d) { return maker(d); });
    cache.Start({{5}, {3}, {9}}, 1);
    cache.Wait();
    CHECK(maker.order == std::vector<int>{5, 3, 9});
}

TEST_CASE("a pipeline a frame needs is made at once, before its turn") {
    Maker maker;
    std::promise<void> open;
    maker.held[0] = open.get_future().share();
    std::future<void> started = maker.started[0].get_future();
    Cache cache([&](const Desc& d) { return maker(d); });
    // the only thread is stuck on the first
    cache.Start(Range(0, 50), 1);
    started.wait();
    Cache::Miss miss;
    CHECK(cache.Get({40}, &miss) == 1040);
    CHECK(miss.made);
    CHECK(cache.Making());
    // there from now on
    miss = {};
    CHECK(cache.Get({40}, &miss) == 1040);
    CHECK_FALSE(miss.made);
    open.set_value();
    cache.Wait();
    CHECK(maker.Times(40) == 1);
    CHECK(cache.Size() == 50);
}

TEST_CASE("a pipeline a thread is making is waited for, not made twice") {
    Maker maker;
    std::promise<void> open;
    maker.held[0] = open.get_future().share();
    std::future<void> started = maker.started[0].get_future();
    Cache cache([&](const Desc& d) { return maker(d); });
    cache.Start(Range(0, 1), 1);
    started.wait();
    std::thread later([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        open.set_value();
    });
    Cache::Miss miss;
    CHECK(cache.Get({0}, &miss) == 1000);
    CHECK_FALSE(miss.made);
    CHECK(miss.waited);
    later.join();
    CHECK(maker.Times(0) == 1);
}

TEST_CASE("one a frame can do without is neither waited for nor made") {
    Maker maker;
    std::promise<void> open;
    maker.held[0] = open.get_future().share();
    std::future<void> started = maker.started[0].get_future();
    Cache cache([&](const Desc& d) { return maker(d); });
    cache.Start(Range(0, 2), 1);
    started.wait();
    CHECK(cache.IfMade({0}) == 0);
    CHECK(cache.IfMade({1}) == 0);
    open.set_value();
    cache.Wait();
    CHECK(cache.IfMade({0}) == 1000);
    CHECK(cache.IfMade({1}) == 1001);
    // with nothing being made ahead, one that was missed is made
    CHECK(cache.IfMade({7}) == 1007);
}

TEST_CASE("more can be added while they're made, and after") {
    Maker maker;
    std::promise<void> open;
    maker.held[0] = open.get_future().share();
    std::future<void> started = maker.started[0].get_future();
    Cache cache([&](const Desc& d) { return maker(d); });
    cache.Start(Range(0, 3), 1);
    started.wait();
    cache.Start(Range(2, 6), 1);
    open.set_value();
    cache.Wait();
    CHECK(cache.Size() == 6);
    CHECK(maker.Times(2) == 1);
    cache.Start(Range(4, 8), 2);
    cache.Wait();
    CHECK(cache.Size() == 8);
    CHECK(maker.Times(4) == 1);
    // nothing to make: nothing starts
    cache.Start({}, 2);
    CHECK_FALSE(cache.Making());
}

TEST_CASE("stopping leaves the rest unmade, and what's made to let go of") {
    Maker maker;
    std::promise<void> open;
    maker.held[1] = open.get_future().share();
    std::future<void> started = maker.started[1].get_future();
    Cache cache([&](const Desc& d) { return maker(d); });
    int finished = 0;
    cache.Start(Range(0, 1000), 1, {}, [&](const Cache::Made&) { finished++; });
    started.wait();
    std::thread later([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        open.set_value();
    });
    // someone waiting for them all is let go too
    std::thread waiting([&] { cache.Wait(); });
    cache.Stop();
    waiting.join();
    later.join();
    CHECK_FALSE(cache.Making());
    CHECK(finished == 0);
    int released = 0;
    cache.Clear([&](int p) { released += p != 0; });
    CHECK(released == 2);
    CHECK(cache.Size() == 0);
    // and it can start again
    maker.held.clear();
    maker.started.clear();
    cache.Start(Range(0, 4), 2);
    cache.Wait();
    CHECK(cache.Size() == 4);
}

TEST_CASE("one that couldn't be made is remembered, not tried again") {
    int tries = 0;
    Cache cache([&](const Desc&) { return tries++, 0; });
    CHECK(cache.Get({3}) == 0);
    CHECK(cache.Get({3}) == 0);
    CHECK(tries == 1);
}

TEST_CASE("a frame drawing while they're made gets each, made once") {
    Maker maker;
    Cache cache([&](const Desc& d) {
        std::this_thread::sleep_for(std::chrono::microseconds(50));
        return maker(d);
    });
    cache.Start(Range(0, 400), 4);
    for (int k = 399; k >= 0; k--) CHECK(cache.Get({k}) == 1000 + k);
    cache.Wait();
    CHECK(cache.Size() == 400);
    for (int k = 0; k < 400; k++) CHECK(maker.Times(k) == 1);
}
