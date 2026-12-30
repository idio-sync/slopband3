// Checks opening files ahead of their use (src/Content/open_ahead.h).

#include <atomic>
#include <chrono>
#include <doctest/doctest.h>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include "src/Content/open_ahead.h"

using band3::content::OpenAhead;

TEST_CASE("a file opened ahead is opened once, and handed over once") {
    auto opens = std::make_shared<std::atomic<int>>(0);
    OpenAhead<std::string> ahead([opens](const std::filesystem::path& path) {
        ++*opens;
        return path.string() + " open";
    });
    CHECK(!ahead.Take("a"));
    ahead.Start("a");
    ahead.Start("a");
    ahead.Start("b");
    CHECK(ahead.size() == 2);
    CHECK(ahead.Take("a") == "a open");
    CHECK(!ahead.Take("a"));
    CHECK(ahead.Take("b") == "b open");
    CHECK(*opens == 2);
    CHECK(ahead.size() == 0);
}

TEST_CASE("files open at the same time, and one still opening is waited for") {
    // each open waits for the other, so one at a time would never finish
    auto both = std::make_shared<std::promise<void>>();
    auto begun = std::make_shared<std::atomic<int>>(0);
    const std::shared_future<void> ready = both->get_future().share();
    OpenAhead<bool> ahead([=](const std::filesystem::path&) {
        if (++*begun == 2) both->set_value();
        return ready.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
    });
    ahead.Start("a");
    ahead.Start("b");
    CHECK(ahead.Take("a") == true);
    CHECK(ahead.Take("b") == true);
}

TEST_CASE("files nobody took are let go, one still opening too") {
    auto file = std::make_shared<int>(1);
    const std::weak_ptr<int> open = file;
    auto go = std::make_shared<std::promise<void>>();
    const std::shared_future<void> gone = go->get_future().share();
    {
        OpenAhead<std::shared_ptr<int>> ahead([held = std::move(file), gone](const std::filesystem::path&) {
            gone.wait();
            return held;
        });
        ahead.Start("a");
        ahead.Clear();
        CHECK(ahead.size() == 0);
        CHECK(!ahead.Take("a"));
        go->set_value();
    }
    for (int i = 0; i < 1000 && !open.expired(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(open.expired());
}
