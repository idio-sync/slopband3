// Checks telling of finished files soon but not too often
// (src/Net/announce_batch.h).

#include <chrono>
#include <doctest/doctest.h>
#include <mutex>
#include <thread>
#include <vector>
#include "src/Net/announce_batch.h"

using band3::AnnounceBatch;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// what was told, and when; shared, as the telling thread may outlive a test
struct Told {
    std::mutex mutex;
    std::vector<AnnounceBatch::Files> files;
    std::vector<Clock::time_point> times;

    size_t count() {
        std::lock_guard lock(mutex);
        return files.size();
    }
    bool Wait(size_t n, std::chrono::milliseconds most = 10s) {
        const auto end = Clock::now() + most;
        while (count() < n && Clock::now() < end) std::this_thread::sleep_for(1ms);
        return count() >= n;
    }
};

AnnounceBatch Batch(std::chrono::milliseconds gap, const std::shared_ptr<Told>& told) {
    return AnnounceBatch(gap, [told](const AnnounceBatch::Files& files) {
        std::lock_guard lock(told->mutex);
        told->files.push_back(files);
        told->times.push_back(Clock::now());
    });
}

}

TEST_CASE("the first file is told of at once, and the next ones together after the gap") {
    const auto told = std::make_shared<Told>();
    auto batch = Batch(400ms, told);
    batch.Add("a");
    REQUIRE(told->Wait(1));
    batch.Add("b");
    batch.Add("c");
    CHECK(told->count() == 1);
    // with nothing else added: a slow download after them holds nothing back
    REQUIRE(told->Wait(2));
    CHECK(told->files[0] == AnnounceBatch::Files{"a"});
    CHECK(told->files[1] == AnnounceBatch::Files{"b", "c"});
    CHECK(told->times[1] - told->times[0] >= 390ms);
}

TEST_CASE("the last files don't wait out the gap") {
    const auto told = std::make_shared<Told>();
    auto batch = Batch(1h, told);
    batch.Flush();  // nothing to tell
    batch.Add("a");
    REQUIRE(told->Wait(1));
    batch.Add("b");
    batch.Flush();
    REQUIRE(told->Wait(2));
    CHECK(told->files[1] == AnnounceBatch::Files{"b"});
    // and that flush isn't kept for the next file
    batch.Add("c");
    CHECK(!told->Wait(3, 50ms));
    batch.Flush();
    CHECK(told->Wait(3));
}

TEST_CASE("a file added after the gap is told of at once") {
    const auto told = std::make_shared<Told>();
    auto batch = Batch(20ms, told);
    batch.Add("a");
    REQUIRE(told->Wait(1));
    std::this_thread::sleep_for(60ms);
    batch.Add("b");
    REQUIRE(told->Wait(2));
    CHECK(told->files[1] == AnnounceBatch::Files{"b"});
}
